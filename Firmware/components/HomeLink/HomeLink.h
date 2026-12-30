////////////////////////////////////////////////////////////////////////////////
//
// HomeLink.h
//
// The device's link to the outside: the home automation system and the voice
// assistant service, as a Raft SysMod. One HTTP(S) client on its own task; the
// main task queues requests and gets each response back through a callback in
// loop(), so nothing in the firmware waits on the network.
//
// Two ways to reach a house (2026-12-05): Home Assistant, as below, or a plain
// webhook (the "webhook" setting): with no HA URL set, callScript() POSTs
// {"action": "<key>", "data": {...}} to the webhook URL, with the device key in
// X-Device-Key, so a house without HA (or the assistant service itself) can act
// on party_on and the rest. Neither is needed for the button to work.
//
// The assistant service ("assistUrl", "assistKey"): the small endpoint in
// Cloud/assist (a Lambda, or the same code on any server) that does speech to
// text, the mode grammar, a reply and text to speech. When its URL is set the
// voice component uses it instead of HA's Assist (PanicButtonVoice.h). The key goes
// in X-Device-Key and is write-only over REST, like the HA token.
//
// What it offers:
// - callScript(key, data, cb): run a Home Assistant script. The device never
//   addresses lights or players itself: "party" and the rest are scripts in HA,
//   and the settings map a key (party_on) to the script's entity id.
// - request(...): any HA REST call (the voice component uses it for speech to
//   text, the conversation agent and text to speech), with a text body or a
//   binary one, and the response as text or written to a file.
// - online: a GET /api/ every pollS seconds (and after a failure) says whether
//   HA can be reached; published as the named value "online".
// - REST for the web page: home/settings (get, and set with query parameters),
//   home/status, home/call?script=<key>, home/scripts (the script entities in
//   HA, through its template API), home/entities (its lights, switches and
//   scenes, the same way), home/check.
// - callService(domain, service, entity, cb): one HA service call on one
//   entity, for the party light and scene chosen on the Mode tab.
//
// Reaching HA: a LAN URL (http://homeassistant.local:8123) with a long-lived
// access token, or through Cloudflare Access with a service token (the two
// CF-Access-Client-* headers) as well. HTTPS uses the ESP-IDF certificate
// bundle and waits for the clock to be set by SNTP.
//
// Settings (NVS namespace "homelink", set from the web page): url, token,
// cfId, cfSecret, room, scripts {key: entity_id}, stt, agent, tts, lang.
// The token and secret are never returned by the API.
//
// Plan: devdocs/panic-button-plan.md section 7
//
////////////////////////////////////////////////////////////////////////////////

#pragma once

#include <functional>
#include <map>
#include <mutex>
#include <vector>
#include <atomic>
#include "RaftArduino.h"
#include "RaftSysMod.h"
#include "RaftJsonNVS.h"
#include "ThreadSafeQueue.h"
#include "APISourceInfo.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

class HomeLink : public RaftSysMod
{
public:
    HomeLink(const char* pModuleName, RaftJsonIF& sysConfig);
    virtual ~HomeLink();

    // Create function (for use by SysManager factory)
    static RaftSysMod* create(const char* pModuleName, RaftJsonIF& sysConfig)
    {
        return new HomeLink(pModuleName, sysConfig);
    }

    // The one instance (for the mode engine and the voice component)
    static HomeLink* instance() { return _pInstance; }

    // A response (delivered on the main task)
    struct Response
    {
        uint32_t id = 0;
        bool ok = false;            // transport ok and HTTP status 2xx
        int status = 0;             // HTTP status (0: no response)
        String error;               // transport error, or why the request wasn't sent
        String body;                // response text (empty when written to a file)
        uint32_t fileLen = 0;       // bytes written to the file (respFile)
        uint32_t durationMs = 0;
        bool toHome = false;        // the request went to the Home Assistant URL (its result sets online)
    };
    typedef std::function<void(const Response& resp)> ResponseCB;

    // A request
    struct Request
    {
        String method = "GET";      // GET or POST
        String path;                // "/api/..." on the configured URL, or a full URL
        String body;                // text body (POST)
        String contentType = "application/json";
        const uint8_t* pBinBody = nullptr;  // binary body instead of text (must stay valid until the callback)
        uint32_t binLen = 0;
        std::vector<String> headers;        // extra "Name: value" headers
        String respFile;            // write the response body to this file instead of returning it
        uint32_t respMax = 8192;    // longest text response kept
        uint32_t timeoutMs = 0;     // 0: the configured timeout
        bool noAuth = false;        // don't add the HA token (a plain URL)
    };

    // Queue a request (any task); the callback runs on the main task. Returns the request id, 0 if not queued
    uint32_t request(Request&& req, ResponseCB cb);

    // Forget a request's callback (its response is dropped)
    void cancelRequest(uint32_t id);

    // Run a Home Assistant script by its settings key (party_on, ...) or an entity id (script.xxx); dataJson is
    // passed as the script's fields ({} for none). Returns the request id, 0 if the key isn't configured
    uint32_t callScript(const String& keyOrEntity, const String& dataJson, ResponseCB cb);

    // Call a Home Assistant service on one entity (light.party / turn_on, scene.disco / turn_on), Home Assistant
    // only (not the webhook). Returns the request id, 0 if not sent
    uint32_t callService(const String& domain, const String& service, const String& entityId, ResponseCB cb);

    // Reachability (the last check) and whether a request could be made now
    bool isOnline() const { return _online; }
    bool isConfigured() const { return _settings.getString("url", "").length() > 0; }     // Home Assistant
    bool webhookConfigured() const { return _settings.getString("webhook", "").length() > 0; }
    bool assistConfigured() const { return _settings.getString("assistUrl", "").length() > 0; }
    // A home action (a script key) can be sent now: HA online, or a webhook (which isn't polled) with no HA
    bool homeReady() const { return isConfigured() ? _online : webhookConfigured(); }
    // The assistant service's URL without a trailing slash, and its auth on a request (the key header, no HA token)
    String assistUrl() const;
    void assistAuth(Request& req) const;

    // Probe a URL (GET; the result is in the status as lastProbe): the assistant service's /health by default.
    // Also the way to check that HTTPS works from the device at all
    uint32_t probe(const String& url);

    // Settings
    String getSetting(const char* pKey, const char* pDefault = "") const { return _settings.getString(pKey, pDefault); }
    // One setting from firmware (the voice component stores the mood said to it); "" clears it
    bool setSetting(const String& key, const String& val) { return setSettings({{key, val}}); }
    String getScriptEntity(const String& key) const;

    // Named values: online (1/0), configured
    virtual double getNamedValue(const char* pValueName, bool& isValid) override;

protected:
    virtual void setup() override final;
    virtual void loop() override final;
    virtual void addRestAPIEndpoints(RestAPIEndpointManager& endpointManager) override final;
    virtual String getDebugJSON() const override final;

private:
    static HomeLink* _pInstance;

    // Config
    uint32_t _pollS = 60;
    uint32_t _timeoutMs = 5000;
    uint32_t _netWaitMs = 8000;         // a request waits this long for Wi-Fi (just awake from standby) before trying
    int _taskCore = 0;
    int _taskPriority = 3;
    uint32_t _taskStack = 12288;

    // Settings (NVS)
    RaftJsonNVS _settings{"homelink"};
    bool setSettings(const std::vector<std::pair<String, String>>& changes);

    // Requests and responses
    struct QueuedRequest
    {
        uint32_t id = 0;
        Request req;
        // Resolved at queue time (settings read on the main task)
        String url;
        String token;
        String cfId;
        String cfSecret;
        uint32_t timeoutMs = 5000;
    };
    std::atomic<uint32_t> _nextReqId{1};
    ThreadSafeQueue<QueuedRequest*> _reqQueue{8};
    ThreadSafeQueue<Response*> _respQueue{16};
    std::map<uint32_t, ResponseCB> _callbacks;
    std::mutex _cbMutex;

    // The HTTP task
    TaskHandle_t _taskHandle = nullptr;
    volatile bool _taskStop = false;
    static void taskEntry(void* pArg);
    void taskLoop();
    void perform(QueuedRequest& q, Response& resp);
    bool performOnce(QueuedRequest& q, Response& resp, bool mayReuse);
    // One HTTPS connection is kept open between requests to the same host (the assistant's /assist then /tts,
    // saving the TLS handshake, about a second on this chip) and dropped after a few idle seconds so the TLS
    // buffers are not held for long; only ever touched by the HTTP task
    void* _pKeptClient = nullptr;       // esp_http_client_handle_t
    String _keptOrigin;                 // scheme://host[:port] of the kept connection
    std::vector<String> _keptHeaders;   // header names set on it, removed before the next request
    uint32_t _keptLastMs = 0;
    uint32_t _keepAliveMs = 15000;
    void dropKept();

    // Online check
    bool _online = false;
    uint32_t _lastPollMs = 0;
    uint32_t _pollReqId = 0;
    uint32_t _lastOkMs = 0;
    int _lastStatus = 0;
    String _lastError;
    uint32_t _reqCount = 0;
    uint32_t _failCount = 0;
    uint32_t _lastCallId = 0;
    String _lastCallResult;
    void checkOnline();
    uint32_t _probeReqId = 0;
    String _probeResult;

    // Script list from HA (home/scripts)
    String _scriptsJson = "[]";
    uint32_t _scriptsFetchedMs = 0;
    uint32_t _scriptsReqId = 0;
    void fetchScripts();

    // Lights, switches and scenes in HA (home/entities), for the party light and scene choices on the page
    String _entitiesJson = "[]";
    uint32_t _entitiesFetchedMs = 0;
    uint32_t _entitiesReqId = 0;
    void fetchEntities();

    // REST
    RaftRetCode apiHome(const String& reqStr, String& respStr, const APISourceInfo& sourceInfo);
    RaftRetCode apiSettings(const String& reqStr, String& respStr, const APISourceInfo& sourceInfo);
    RaftRetCode apiStatus(const String& reqStr, String& respStr, const APISourceInfo& sourceInfo);
    RaftRetCode apiCall(const String& reqStr, String& respStr, const APISourceInfo& sourceInfo);
    RaftRetCode apiScripts(const String& reqStr, String& respStr, const APISourceInfo& sourceInfo);
    RaftRetCode apiEntities(const String& reqStr, String& respStr, const APISourceInfo& sourceInfo);
    RaftRetCode apiCheck(const String& reqStr, String& respStr, const APISourceInfo& sourceInfo);
    RaftRetCode apiProbe(const String& reqStr, String& respStr, const APISourceInfo& sourceInfo);
    String statusJSON() const;

    static bool timeIsSet();
    static String jsonEscape(const String& s);

    static constexpr const char* MODULE_PREFIX = "HomeLink";
};
