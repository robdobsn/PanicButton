////////////////////////////////////////////////////////////////////////////////
//
// HomeLink.cpp
//
// The link to Home Assistant - see HomeLink.h
//
////////////////////////////////////////////////////////////////////////////////

#include "HomeLink.h"
#include "NetworkSystem.h"
#include <algorithm>
#include <time.h>
#include "RaftUtils.h"
#include "RaftJson.h"
#include "RestAPIEndpointManager.h"
#include "SysManagerIF.h"
#include "esp_http_client.h"
#include "esp_crt_bundle.h"
#include "esp_timer.h"
#include "esp_heap_caps.h"

HomeLink* HomeLink::_pInstance = nullptr;

// Settings keys (what the web page can set)
static const char* const SETTING_KEYS[] = {"url", "token", "cfId", "cfSecret", "room", "scripts", "stt", "agent", "tts", "lang",
                                           "webhook", "assistUrl", "assistKey", "mood"};
static const char* const SECRET_KEYS[] = {"token", "cfSecret", "assistKey"};

/////////////////////////////////////////////////////////////////////////////////////////////////////////////////
HomeLink::HomeLink(const char* pModuleName, RaftJsonIF& sysConfig)
    : RaftSysMod(pModuleName, sysConfig)
{
    _pInstance = this;
}

HomeLink::~HomeLink()
{
    _taskStop = true;
    _pInstance = nullptr;
}

/////////////////////////////////////////////////////////////////////////////////////////////////////////////////
/// @brief Setup: config and the HTTP task
void HomeLink::setup()
{
    _pollS = configGetInt("pollS", _pollS);
    _timeoutMs = std::clamp<uint32_t>(configGetInt("timeoutMs", _timeoutMs), 1000, 60000);
    _netWaitMs = std::clamp<uint32_t>(configGetInt("netWaitMs", _netWaitMs), 0, 30000);
    _keepAliveMs = std::clamp<uint32_t>(configGetInt("keepAliveMs", _keepAliveMs), 0, 120000);
    _taskCore = configGetInt("taskCore", _taskCore);
    _taskPriority = configGetInt("taskPriority", _taskPriority);
    _taskStack = configGetInt("taskStack", _taskStack);

    BaseType_t rslt = xTaskCreatePinnedToCore(taskEntry, "HomeLink", _taskStack, this, _taskPriority, &_taskHandle, _taskCore);
    if (rslt != pdPASS)
    {
        _taskHandle = nullptr;
        LOG_E(MODULE_PREFIX, "setup task create failed");
    }
    String url = _settings.getString("url", "");
    LOG_I(MODULE_PREFIX, "setup url %s token %s cloudflare %s room %s webhook %s assist %s key %s pollS %d timeoutMs %d",
                url.length() ? url.c_str() : "(not set)",
                _settings.getString("token", "").length() ? "set" : "not set",
                _settings.getString("cfId", "").length() ? "set" : "not set",
                _settings.getString("room", "").c_str(),
                webhookConfigured() ? "set" : "not set",
                assistConfigured() ? assistUrl().c_str() : "(not set)",
                _settings.getString("assistKey", "").length() ? "set" : "not set", (int)_pollS, (int)_timeoutMs);
}

/////////////////////////////////////////////////////////////////////////////////////////////////////////////////
/// @brief Loop: deliver responses to their callbacks, and the online check
void HomeLink::loop()
{
    Response* pResp = nullptr;
    while (_respQueue.get(pResp, 0))
    {
        if (!pResp)
            continue;
        ResponseCB cb;
        {
            std::lock_guard<std::mutex> lock(_cbMutex);
            auto it = _callbacks.find(pResp->id);
            if (it != _callbacks.end())
            {
                cb = it->second;
                _callbacks.erase(it);
            }
        }
        _lastStatus = pResp->status;
        if (pResp->ok)
        {
            _lastOkMs = millis();
            if (pResp->toHome)
            {
                if (!_online)
                    LOG_I(MODULE_PREFIX, "online");
                _online = true;
            }
        }
        else
        {
            _failCount++;
            _lastError = pResp->error.length() ? pResp->error : ("HTTP " + String(pResp->status));
            // A transport failure means HA can't be reached; an HTTP error means it can. Requests to other hosts
            // (the assistant service, a probe, a webhook) say nothing about HA
            if (pResp->toHome && (pResp->status == 0))
            {
                if (_online)
                    LOG_W(MODULE_PREFIX, "offline: %s", _lastError.c_str());
                _online = false;
            }
        }
        if (cb)
            cb(*pResp);
        delete pResp;
    }

    // Online check: every pollS, sooner after a failure (and only once HA is configured)
    uint32_t nowMs = millis();
    uint32_t pollMs = (_online ? _pollS : std::min<uint32_t>(_pollS, 15)) * 1000;
    if (isConfigured() && (_pollReqId == 0) && ((_lastPollMs == 0) || Raft::isTimeout(nowMs, _lastPollMs, pollMs)))
        checkOnline();
}

/////////////////////////////////////////////////////////////////////////////////////////////////////////////////
/// @brief Queue a request (any task)
uint32_t HomeLink::request(Request&& req, ResponseCB cb)
{
    if (!_taskHandle)
        return 0;
    QueuedRequest* pQ = new QueuedRequest();
    if (!pQ)
        return 0;
    pQ->id = _nextReqId++;
    if (pQ->id == 0)
        pQ->id = _nextReqId++;
    pQ->req = std::move(req);
    pQ->url = _settings.getString("url", "");
    while (pQ->url.endsWith("/"))
        pQ->url = pQ->url.substring(0, pQ->url.length() - 1);
    pQ->token = _settings.getString("token", "");
    pQ->cfId = _settings.getString("cfId", "");
    pQ->cfSecret = _settings.getString("cfSecret", "");
    pQ->timeoutMs = pQ->req.timeoutMs ? pQ->req.timeoutMs : _timeoutMs;
    uint32_t id = pQ->id;
    if (cb)
    {
        std::lock_guard<std::mutex> lock(_cbMutex);
        _callbacks[id] = cb;
    }
    if (!_reqQueue.put(pQ, 0))
    {
        std::lock_guard<std::mutex> lock(_cbMutex);
        _callbacks.erase(id);
        delete pQ;
        LOG_W(MODULE_PREFIX, "request queue full");
        return 0;
    }
    _reqCount++;
    return id;
}

void HomeLink::cancelRequest(uint32_t id)
{
    std::lock_guard<std::mutex> lock(_cbMutex);
    _callbacks.erase(id);
}

/////////////////////////////////////////////////////////////////////////////////////////////////////////////////
/// @brief The entity id for a script key from the settings (scripts: {"party_on": "script.panicbutton_party_on"}),
///        or the key itself if it already names an entity
String HomeLink::getScriptEntity(const String& key) const
{
    if (key.startsWith("script."))
        return key;
    String entity = _settings.getString(("scripts/" + key).c_str(), "");
    if (entity.length() == 0)
        return "";
    return entity.startsWith("script.") ? entity : ("script." + entity);
}

/////////////////////////////////////////////////////////////////////////////////////////////////////////////////
/// @brief The assistant service
String HomeLink::assistUrl() const
{
    String url = _settings.getString("assistUrl", "");
    url.trim();
    while (url.endsWith("/"))
        url = url.substring(0, url.length() - 1);
    return url;
}

void HomeLink::assistAuth(Request& req) const
{
    req.noAuth = true;
    String key = _settings.getString("assistKey", "");
    if (key.length())
        req.headers.push_back("X-Device-Key: " + key);
}

/////////////////////////////////////////////////////////////////////////////////////////////////////////////////
/// @brief Probe a URL: a GET, the result kept for the status
uint32_t HomeLink::probe(const String& urlIn)
{
    String url = urlIn;
    if (url.length() == 0)
        url = assistConfigured() ? (assistUrl() + "/health") : _settings.getString("url", "");
    if (!url.startsWith("http"))
    {
        _probeResult = "no URL to probe";
        return 0;
    }
    Request req;
    req.path = url;
    req.respMax = 200;
    req.timeoutMs = 15000;
    if (assistConfigured() && url.startsWith(assistUrl()))
        assistAuth(req);
    else
        req.noAuth = true;
    _probeResult = "probing " + url;
    _probeReqId = request(std::move(req), [this, url](const Response& resp) {
        _probeReqId = 0;
        _probeResult = url + (resp.ok ? " ok" : " failed") + " HTTP " + String(resp.status) + " in " + String(resp.durationMs) + " ms" +
                    (resp.error.length() ? (": " + resp.error) : "") + (resp.body.length() ? (" - " + resp.body.substring(0, 80)) : "");
        LOG_I(MODULE_PREFIX, "probe %s", _probeResult.c_str());
    });
    return _probeReqId;
}

/////////////////////////////////////////////////////////////////////////////////////////////////////////////////
/// @brief Run a home action: a Home Assistant script (POST /api/services/script/<object_id> with the data as
///        fields), or, with no HA URL but a webhook, POST {"action": key, "data": ...} to the webhook
uint32_t HomeLink::callScript(const String& keyOrEntity, const String& dataJson, ResponseCB cb)
{
    if (!isConfigured() && webhookConfigured())
    {
        Request req;
        req.method = "POST";
        req.path = _settings.getString("webhook", "");
        req.body = String(R"({"action":")") + jsonEscape(keyOrEntity) + R"(","data":)" +
                    ((dataJson.length() && dataJson.startsWith("{")) ? dataJson : String("{}")) + "}";
        req.respMax = 512;
        assistAuth(req);
        String key = keyOrEntity;
        uint32_t id = request(std::move(req), [this, cb, key](const Response& resp) {
            _lastCallResult = "webhook " + key + (resp.ok ? " ok" : (" failed " + (resp.error.length() ? resp.error : String("HTTP ") + String(resp.status))));
            LOG_I(MODULE_PREFIX, "callScript %s", _lastCallResult.c_str());
            if (cb)
                cb(resp);
        });
        _lastCallId = id;
        return id;
    }
    String entity = getScriptEntity(keyOrEntity);
    if (entity.length() == 0)
    {
        LOG_W(MODULE_PREFIX, "callScript no script configured for %s", keyOrEntity.c_str());
        return 0;
    }
    Request req;
    req.method = "POST";
    req.path = "/api/services/script/" + entity.substring(7);
    req.body = (dataJson.length() && dataJson.startsWith("{")) ? dataJson : "{}";
    req.respMax = 512;
    uint32_t id = request(std::move(req), [this, cb, entity](const Response& resp) {
        _lastCallResult = entity + (resp.ok ? " ok" : (" failed " + (resp.error.length() ? resp.error : String("HTTP ") + String(resp.status))));
        LOG_I(MODULE_PREFIX, "callScript %s", _lastCallResult.c_str());
        if (cb)
            cb(resp);
    });
    _lastCallId = id;
    return id;
}

/////////////////////////////////////////////////////////////////////////////////////////////////////////////////
/// @brief One HA service on one entity: POST /api/services/<domain>/<service> {"entity_id": ...}
uint32_t HomeLink::callService(const String& domain, const String& service, const String& entityId, ResponseCB cb)
{
    if (!isConfigured() || (domain.length() == 0) || (service.length() == 0) || (entityId.length() == 0))
        return 0;
    Request req;
    req.method = "POST";
    req.path = "/api/services/" + domain + "/" + service;
    req.body = String(R"({"entity_id":")") + jsonEscape(entityId) + "\"}";
    req.respMax = 512;
    String what = domain + "." + service + " " + entityId;
    uint32_t id = request(std::move(req), [this, cb, what](const Response& resp) {
        _lastCallResult = what + (resp.ok ? " ok" : (" failed " + (resp.error.length() ? resp.error : String("HTTP ") + String(resp.status))));
        LOG_I(MODULE_PREFIX, "callService %s", _lastCallResult.c_str());
        if (cb)
            cb(resp);
    });
    _lastCallId = id;
    return id;
}

/////////////////////////////////////////////////////////////////////////////////////////////////////////////////
/// @brief Online check: GET /api/ (200 with a valid token; 401 says HA is there but the token is wrong)
void HomeLink::checkOnline()
{
    _lastPollMs = millis();
    Request req;
    req.path = "/api/";
    req.respMax = 256;
    _pollReqId = request(std::move(req), [this](const Response& resp) {
        _pollReqId = 0;
        if (resp.status == 401)
            _lastError = "HA rejected the token (401)";
    });
}

/////////////////////////////////////////////////////////////////////////////////////////////////////////////////
/// @brief The script entities in HA, through the template API (a small reply, unlike /api/states)
void HomeLink::fetchScripts()
{
    if (_scriptsReqId != 0)
        return;
    Request req;
    req.method = "POST";
    req.path = "/api/template";
    req.body = R"({"template":"[{% for s in states.script %}{\"e\":\"{{ s.entity_id }}\",\"n\":\"{{ s.name | replace('\"', '') }}\"}{% if not loop.last %},{% endif %}{% endfor %}]"})";
    req.respMax = 16384;
    _scriptsReqId = request(std::move(req), [this](const Response& resp) {
        _scriptsReqId = 0;
        if (resp.ok && resp.body.startsWith("["))
        {
            _scriptsJson = resp.body;
            _scriptsFetchedMs = millis();
        }
    });
}

/////////////////////////////////////////////////////////////////////////////////////////////////////////////////
/// @brief The lights, switches and scenes in HA, the same way as the scripts
void HomeLink::fetchEntities()
{
    if (_entitiesReqId != 0)
        return;
    Request req;
    req.method = "POST";
    req.path = "/api/template";
    req.body = R"({"template":"[{% for s in states.light | list + states.switch | list + states.scene | list %}{\"e\":\"{{ s.entity_id }}\",\"n\":\"{{ s.name | replace('\"', '') }}\"}{% if not loop.last %},{% endif %}{% endfor %}]"})";
    req.respMax = 24576;
    _entitiesReqId = request(std::move(req), [this](const Response& resp) {
        _entitiesReqId = 0;
        if (resp.ok && resp.body.startsWith("["))
        {
            _entitiesJson = resp.body;
            _entitiesFetchedMs = millis();
        }
    });
}

/////////////////////////////////////////////////////////////////////////////////////////////////////////////////
/// @brief The HTTP task: one request at a time
void HomeLink::taskEntry(void* pArg)
{
    ((HomeLink*)pArg)->taskLoop();
    vTaskDelete(nullptr);
}

void HomeLink::taskLoop()
{
    while (!_taskStop)
    {
        QueuedRequest* pQ = nullptr;
        if (!_reqQueue.get(pQ, 10) || !pQ)
        {
            // Nothing queued: the queue's wait is only for its lock, so sleep here; a kept connection is
            // dropped once it has been idle for a while (TLS buffers are a few tens of KB)
            if (_pKeptClient && Raft::isTimeout(millis(), _keptLastMs, _keepAliveMs))
                dropKept();
            vTaskDelay(pdMS_TO_TICKS(20));
            continue;
        }
        Response* pResp = new Response();
        if (pResp)
        {
            pResp->id = pQ->id;
            pResp->toHome = !pQ->req.path.startsWith("http") && !pQ->req.noAuth;
            perform(*pQ, *pResp);
            if (!_respQueue.put(pResp, 100))
                delete pResp;
        }
        delete pQ;
    }
}

bool HomeLink::timeIsSet()
{
    return time(nullptr) > 1600000000;
}

/////////////////////////////////////////////////////////////////////////////////////////////////////////////////
/// @brief Perform a request (HTTP task): open, write the body, read the response (to text or a file).
/// A kept connection is tried first; if it has gone stale (the server closed it while idle), once more fresh
void HomeLink::perform(QueuedRequest& q, Response& resp)
{
    // Wi-Fi not up (it is paused in standby, and the press that wakes the button may ask at once): wait for it a
    // while rather than fail. The kept connection didn't survive the pause
    uint32_t waitStartMs = millis();
    if (!networkSystem.isWifiStaConnectedWithIP())
    {
        dropKept();
        while (!networkSystem.isWifiStaConnectedWithIP() && !_taskStop && !Raft::isTimeout(millis(), waitStartMs, _netWaitMs))
            vTaskDelay(pdMS_TO_TICKS(100));
        LOG_I(MODULE_PREFIX, "waited %u ms for Wi-Fi: %s", (unsigned)(millis() - waitStartMs),
                    networkSystem.isWifiStaConnectedWithIP() ? "up" : "still down");
    }
    if (!performOnce(q, resp, true))
    {
        LOG_I(MODULE_PREFIX, "kept connection to %s was stale, reconnecting", _keptOrigin.c_str());
        dropKept();
        resp.error = "";
        resp.status = 0;
        resp.body = "";
        resp.fileLen = 0;
        performOnce(q, resp, false);
    }
}

/// @brief Drop the kept connection (HTTP task)
void HomeLink::dropKept()
{
    if (_pKeptClient)
    {
        esp_http_client_close((esp_http_client_handle_t)_pKeptClient);
        esp_http_client_cleanup((esp_http_client_handle_t)_pKeptClient);
    }
    _pKeptClient = nullptr;
    _keptOrigin = "";
    _keptHeaders.clear();
}

/// @brief One attempt; false only when a reused connection failed before any response arrived (worth a retry)
bool HomeLink::performOnce(QueuedRequest& q, Response& resp, bool mayReuse)
{
    int64_t startUs = esp_timer_get_time();
    String url = q.req.path.startsWith("http") ? q.req.path : (q.url + q.req.path);
    if (url.length() == 0 || !url.startsWith("http"))
    {
        resp.error = "no URL configured";
        return true;
    }
    bool https = url.startsWith("https");
    if (https && !timeIsSet())
    {
        resp.error = "clock not set yet (HTTPS needs it)";
        return true;
    }
    // scheme://host[:port], the part a connection is good for
    int originEnd = url.indexOf('/', 8);
    String origin = (originEnd > 0) ? url.substring(0, originEnd) : url;

    // The kept connection if it is to this origin, else a new client
    esp_http_client_handle_t client = nullptr;
    bool reused = false;
    if (mayReuse && _pKeptClient && https && origin.equals(_keptOrigin))
    {
        client = (esp_http_client_handle_t)_pKeptClient;
        _pKeptClient = nullptr;
        reused = true;
        for (auto& name : _keptHeaders)
            esp_http_client_delete_header(client, name.c_str());
        _keptHeaders.clear();
        esp_http_client_set_url(client, url.c_str());
        esp_http_client_set_method(client, (q.req.method == "POST") ? HTTP_METHOD_POST : HTTP_METHOD_GET);
        esp_http_client_set_timeout_ms(client, q.timeoutMs);
    }
    else
    {
        dropKept();
        esp_http_client_config_t config = {};
        config.url = url.c_str();
        config.method = (q.req.method == "POST") ? HTTP_METHOD_POST : HTTP_METHOD_GET;
        config.timeout_ms = q.timeoutMs;
        config.buffer_size = 2048;
        config.buffer_size_tx = 2048;
        config.disable_auto_redirect = false;
        config.max_redirection_count = 3;
        config.keep_alive_enable = https;
        if (https)
            config.crt_bundle_attach = esp_crt_bundle_attach;
        client = esp_http_client_init(&config);
        if (!client)
        {
            resp.error = "client init failed";
            return true;
        }
    }

    // Headers (remembered so a kept connection can shed them before its next request)
    std::vector<String> headerNames;
    auto setHeader = [&](const char* pName, const String& val) {
        esp_http_client_set_header(client, pName, val.c_str());
        headerNames.push_back(pName);
    };
    if (!q.req.noAuth && q.token.length())
        setHeader("Authorization", "Bearer " + q.token);
    if (q.cfId.length() && q.cfSecret.length())
    {
        setHeader("CF-Access-Client-Id", q.cfId);
        setHeader("CF-Access-Client-Secret", q.cfSecret);
    }
    bool hasBody = (q.req.pBinBody && q.req.binLen) || (q.req.body.length() > 0);
    if (hasBody && q.req.contentType.length())
        setHeader("Content-Type", q.req.contentType);
    for (auto& hdr : q.req.headers)
    {
        int colon = hdr.indexOf(':');
        if (colon > 0)
        {
            String val = hdr.substring(colon + 1);
            val.trim();
            setHeader(hdr.substring(0, colon).c_str(), val);
        }
    }

    // Open and send the body
    size_t bodyLen = (q.req.pBinBody && q.req.binLen) ? q.req.binLen : q.req.body.length();
    esp_err_t err = esp_http_client_open(client, bodyLen);
    if (err != ESP_OK)
    {
        resp.error = String("connect failed: ") + esp_err_to_name(err);
        esp_http_client_cleanup(client);
        return !reused;
    }
    bool writeOk = true;
    if (bodyLen)
    {
        const uint8_t* pData = q.req.pBinBody ? q.req.pBinBody : (const uint8_t*)q.req.body.c_str();
        size_t sent = 0;
        while (sent < bodyLen)
        {
            size_t chunk = std::min<size_t>(4096, bodyLen - sent);
            int wrote = esp_http_client_write(client, (const char*)pData + sent, chunk);
            if (wrote <= 0)
            {
                writeOk = false;
                break;
            }
            sent += wrote;
        }
    }
    if (!writeOk)
    {
        resp.error = "send failed";
        esp_http_client_close(client);
        esp_http_client_cleanup(client);
        return !reused;
    }

    // Response
    int64_t contentLen = esp_http_client_fetch_headers(client);
    if (contentLen < 0 && reused)
    {
        // The server had closed the idle connection
        esp_http_client_close(client);
        esp_http_client_cleanup(client);
        return false;
    }
    resp.status = esp_http_client_get_status_code(client);
    FILE* pFile = nullptr;
    if (q.req.respFile.length())
    {
        pFile = fopen(q.req.respFile.c_str(), "wb");
        if (!pFile)
            resp.error = "can't write " + q.req.respFile;
    }
    uint8_t buf[1024];
    uint32_t total = 0;
    while (true)
    {
        int got = esp_http_client_read(client, (char*)buf, sizeof(buf));
        if (got < 0)
        {
            resp.error = "read failed";
            break;
        }
        if (got == 0)
            break;
        total += got;
        if (pFile)
        {
            if (fwrite(buf, 1, got, pFile) != (size_t)got)
            {
                resp.error = "file write failed";
                break;
            }
            resp.fileLen += got;
        }
        else if (resp.body.length() < q.req.respMax)
        {
            uint32_t keep = std::min<uint32_t>(got, q.req.respMax - resp.body.length());
            resp.body.concat((const char*)buf, keep);
        }
        if ((contentLen > 0) && (total >= (uint32_t)contentLen))
            break;
    }
    if (pFile)
        fclose(pFile);
    resp.ok = (resp.error.length() == 0) && (resp.status >= 200) && (resp.status < 300);
    resp.durationMs = (uint32_t)((esp_timer_get_time() - startUs) / 1000);
    if (https && (resp.error.length() == 0) && (resp.status > 0))
    {
        // Keep the connection for the next request to this host (the reply's /tts follows /assist within seconds)
        _pKeptClient = client;
        _keptOrigin = origin;
        _keptHeaders = headerNames;
        _keptLastMs = millis();
        if (reused)
            LOG_I(MODULE_PREFIX, "reused the connection to %s (%u ms)", origin.c_str(), (unsigned)resp.durationMs);
    }
    else
    {
        esp_http_client_close(client);
        esp_http_client_cleanup(client);
    }
    return true;
}

/////////////////////////////////////////////////////////////////////////////////////////////////////////////////
/// @brief Named values: online, configured
double HomeLink::getNamedValue(const char* pValueName, bool& isValid)
{
    isValid = true;
    if (strcasecmp(pValueName, "online") == 0) return _online ? 1 : 0;
    if (strcasecmp(pValueName, "configured") == 0) return isConfigured() ? 1 : 0;
    isValid = false;
    return 0;
}

/////////////////////////////////////////////////////////////////////////////////////////////////////////////////
/// @brief Settings: apply changes (name/value pairs) and save the whole document
bool HomeLink::setSettings(const std::vector<std::pair<String, String>>& changes)
{
    String json = "{";
    bool first = true;
    for (const char* pKey : SETTING_KEYS)
    {
        String val = _settings.getString(pKey, "");
        bool isObject = strcmp(pKey, "scripts") == 0;
        for (auto& ch : changes)
            if (ch.first == pKey)
                val = ch.second;
        if (isObject && !val.startsWith("{"))
            val = "{}";
        json += String(first ? "" : ",") + "\"" + pKey + "\":";
        json += isObject ? val : ("\"" + jsonEscape(val) + "\"");
        first = false;
    }
    json += "}";
    bool ok = _settings.setJsonDoc(json.c_str());
    if (!ok)
        LOG_W(MODULE_PREFIX, "setSettings save failed");
    // Settings changed: check again soon
    _lastPollMs = 0;
    return ok;
}

String HomeLink::jsonEscape(const String& s)
{
    return Raft::escapeString(s.c_str(), true);
}

/////////////////////////////////////////////////////////////////////////////////////////////////////////////////
/// @brief REST
void HomeLink::addRestAPIEndpoints(RestAPIEndpointManager& endpointManager)
{
    // One endpoint, "home", with the sub-command as the second path element (endpoint names are single words)
    endpointManager.addEndpoint("home", RestAPIEndpoint::ENDPOINT_CALLBACK, RestAPIEndpoint::ENDPOINT_GET,
                std::bind(&HomeLink::apiHome, this, std::placeholders::_1, std::placeholders::_2, std::placeholders::_3),
                "Home and assistant links: home/settings (get, secrets masked; set with ?url=...&token=...&cfId=...&cfSecret=...&room=...&scripts=<json>&stt=...&agent=...&tts=...&lang=..."
                "&webhook=<url>&assistUrl=<url>&assistKey=...; clear=<key,key> empties settings), home/status, home/call?script=<key or script.entity>[&data=<json>], "
                "home/scripts (the script entities in HA), home/entities (its lights, switches and scenes), home/check, home/probe[?url=<url>] (GET a URL; the assistant's /health by default)");
}

RaftRetCode HomeLink::apiHome(const String& reqStr, String& respStr, const APISourceInfo& sourceInfo)
{
    String sub = RestAPIEndpointManager::getNthArgStr(reqStr.c_str(), 1);
    if (sub.equalsIgnoreCase("settings")) return apiSettings(reqStr, respStr, sourceInfo);
    if (sub.equalsIgnoreCase("status")) return apiStatus(reqStr, respStr, sourceInfo);
    if (sub.equalsIgnoreCase("call")) return apiCall(reqStr, respStr, sourceInfo);
    if (sub.equalsIgnoreCase("scripts")) return apiScripts(reqStr, respStr, sourceInfo);
    if (sub.equalsIgnoreCase("entities")) return apiEntities(reqStr, respStr, sourceInfo);
    if (sub.equalsIgnoreCase("check")) return apiCheck(reqStr, respStr, sourceInfo);
    if (sub.equalsIgnoreCase("probe")) return apiProbe(reqStr, respStr, sourceInfo);
    return Raft::setJsonErrorResult(reqStr.c_str(), respStr, "failUnknownAPI");
}

RaftRetCode HomeLink::apiProbe(const String& reqStr, String& respStr, const APISourceInfo& sourceInfo)
{
    std::vector<String> params;
    std::vector<RaftJson::NameValuePair> nvs;
    RestAPIEndpointManager::getParamsAndNameValues(reqStr.c_str(), params, nvs);
    String url;
    for (auto& nv : nvs)
        if (nv.name == "url") url = nv.value;
    if (_probeReqId != 0)
        return Raft::setJsonErrorResult(reqStr.c_str(), respStr, "probeInProgress");
    uint32_t id = probe(url);
    if (id == 0)
        return Raft::setJsonErrorResult(reqStr.c_str(), respStr, _probeResult.c_str());
    return Raft::setJsonBoolResult(reqStr.c_str(), respStr, true, ("\"id\":" + String(id)).c_str());
}

RaftRetCode HomeLink::apiSettings(const String& reqStr, String& respStr, const APISourceInfo& sourceInfo)
{
    std::vector<String> params;
    std::vector<RaftJson::NameValuePair> nvs;
    RestAPIEndpointManager::getParamsAndNameValues(reqStr.c_str(), params, nvs);
    if (nvs.size() > 0)
    {
        std::vector<std::pair<String, String>> changes;
        for (auto& nv : nvs)
        {
            // clear=<key>[,<key>]: empty those settings (the REST parser drops an empty last value, so "url=" alone can't)
            if (nv.name == "clear")
            {
                int start = 0;
                while (start <= (int)nv.value.length())
                {
                    int comma = nv.value.indexOf(',', start);
                    String key = nv.value.substring(start, comma < 0 ? nv.value.length() : comma);
                    key.trim();
                    bool knownKey = false;
                    for (const char* pKey : SETTING_KEYS)
                        if (key == pKey)
                            knownKey = true;
                    if (!knownKey)
                        return Raft::setJsonErrorResult(reqStr.c_str(), respStr, ("unknown setting " + key).c_str());
                    changes.push_back({key, ""});
                    if (comma < 0)
                        break;
                    start = comma + 1;
                }
                continue;
            }
            bool known = false;
            for (const char* pKey : SETTING_KEYS)
                if (nv.name == pKey)
                    known = true;
            if (!known)
                return Raft::setJsonErrorResult(reqStr.c_str(), respStr, ("unknown setting " + nv.name).c_str());
            changes.push_back({nv.name, nv.value});
        }
        if (!setSettings(changes))
            return Raft::setJsonErrorResult(reqStr.c_str(), respStr, "saveFailed");
    }
    String json = "\"settings\":{";
    bool first = true;
    for (const char* pKey : SETTING_KEYS)
    {
        bool secret = false;
        for (const char* pS : SECRET_KEYS)
            if (strcmp(pKey, pS) == 0)
                secret = true;
        String val = _settings.getString(pKey, "");
        json += String(first ? "" : ",") + "\"" + pKey + "\":";
        if (secret)
            json += val.length() ? "true" : "false";
        else if (strcmp(pKey, "scripts") == 0)
            json += val.startsWith("{") ? val : "{}";
        else
            json += "\"" + jsonEscape(val) + "\"";
        first = false;
    }
    json += "}";
    return Raft::setJsonBoolResult(reqStr.c_str(), respStr, true, json.c_str());
}

String HomeLink::statusJSON() const
{
    char buf[400];
    snprintf(buf, sizeof(buf),
                R"("online":%d,"configured":%d,"timeSet":%d,"lastStatus":%d,"lastOkS":%d,"reqs":%u,"fails":%u,"queued":%u,"pending":%u,)",
                _online, isConfigured(), timeIsSet(), _lastStatus, _lastOkMs ? (int)((millis() - _lastOkMs) / 1000) : -1,
                (unsigned)_reqCount, (unsigned)_failCount, (unsigned)const_cast<ThreadSafeQueue<QueuedRequest*>&>(_reqQueue).count(),
                (unsigned)_callbacks.size());
    return String(buf) + "\"lastError\":\"" + jsonEscape(_lastError) + "\",\"lastCall\":\"" + jsonEscape(_lastCallResult) + "\"" +
                ",\"webhook\":" + String(webhookConfigured() ? 1 : 0) + ",\"assist\":" + String(assistConfigured() ? 1 : 0) +
                ",\"probing\":" + String(_probeReqId != 0 ? 1 : 0) + ",\"lastProbe\":\"" + jsonEscape(_probeResult) + "\"" +
                ",\"heapFree\":" + String((unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL)) +
                ",\"heapMin\":" + String((unsigned)heap_caps_get_minimum_free_size(MALLOC_CAP_INTERNAL));
}

RaftRetCode HomeLink::apiStatus(const String& reqStr, String& respStr, const APISourceInfo& sourceInfo)
{
    return Raft::setJsonBoolResult(reqStr.c_str(), respStr, true, statusJSON().c_str());
}

RaftRetCode HomeLink::apiCall(const String& reqStr, String& respStr, const APISourceInfo& sourceInfo)
{
    std::vector<String> params;
    std::vector<RaftJson::NameValuePair> nvs;
    RestAPIEndpointManager::getParamsAndNameValues(reqStr.c_str(), params, nvs);
    String script, data = "{}";
    for (auto& nv : nvs)
    {
        if (nv.name == "script") script = nv.value;
        else if (nv.name == "data") data = nv.value;
    }
    if (script.length() == 0)
        return Raft::setJsonErrorResult(reqStr.c_str(), respStr, "noScript");
    if (!isConfigured())
        return Raft::setJsonErrorResult(reqStr.c_str(), respStr, "notConfigured");
    uint32_t id = callScript(script, data, nullptr);
    if (id == 0)
        return Raft::setJsonErrorResult(reqStr.c_str(), respStr, "notSent (no such script key, or queue full)");
    _lastCallResult = "running " + script;
    return Raft::setJsonBoolResult(reqStr.c_str(), respStr, true, ("\"id\":" + String(id)).c_str());
}

RaftRetCode HomeLink::apiScripts(const String& reqStr, String& respStr, const APISourceInfo& sourceInfo)
{
    if (isConfigured())
        fetchScripts();
    String json = "\"scripts\":" + _scriptsJson + ",\"ageS\":" +
                String(_scriptsFetchedMs ? (int)((millis() - _scriptsFetchedMs) / 1000) : -1) + ",\"fetching\":" + String(_scriptsReqId != 0);
    return Raft::setJsonBoolResult(reqStr.c_str(), respStr, true, json.c_str());
}

RaftRetCode HomeLink::apiEntities(const String& reqStr, String& respStr, const APISourceInfo& sourceInfo)
{
    if (isConfigured())
        fetchEntities();
    String json = "\"entities\":" + _entitiesJson + ",\"ageS\":" +
                String(_entitiesFetchedMs ? (int)((millis() - _entitiesFetchedMs) / 1000) : -1) + ",\"fetching\":" + String(_entitiesReqId != 0);
    return Raft::setJsonBoolResult(reqStr.c_str(), respStr, true, json.c_str());
}

RaftRetCode HomeLink::apiCheck(const String& reqStr, String& respStr, const APISourceInfo& sourceInfo)
{
    if (!isConfigured())
        return Raft::setJsonErrorResult(reqStr.c_str(), respStr, "notConfigured");
    if (_pollReqId == 0)
        checkOnline();
    return Raft::setJsonBoolResult(reqStr.c_str(), respStr, true, statusJSON().c_str());
}

String HomeLink::getDebugJSON() const
{
    return "{" + statusJSON() + "}";
}
