////////////////////////////////////////////////////////////////////////////////
//
// PanicButtonModes.h
//
// The panic button's mode engine as a Raft device (static, "class":
// "PanicButtonModes"): button gestures, the mode selector, the tree of sub-modes and
// variants, and a sequencer that runs one action at a time.
//
// The button is the plunger over IR3, read as the light device's pressed bit.
// Gestures: press (what the selected mode says), double press (next mode,
// announced by its spoken name, the clip mode_<name>), long press (stop what is
// running: a toggle sub-mode off, a voice request cancelled), very long press
// (the "setup" action, if there is one). In one-shot modes and dice a press acts
// at once on release (instantPress); a second click then stops it and moves on,
// and the variant it took goes back. Party and voice wait out the double-press
// window, since starting them calls the house or opens the microphone.
//
// Modes are a tree (plan section 4.2). The selector is "random" or one sub-mode.
// A sub-mode is a group of variants; a variant is one action file in actionsDir
// with a "submode" key (and optionally "variant", a display name), or one WAV
// in a folder the config gives a sub-mode ("folders": {"party": "/sd/party"}:
// each song is a variant that plays it, titled from the folder's tracks.json).
// Sub-modes come in four kinds: one-shot (a press runs a variant: panic, fun,
// cars, party's songs), toggle (the file has "on" and "off" step lists: a press
// turns the variant on, the next turns it off), request (a press starts a voice
// request through PanicButtonVoice: voice, which is built in and has no files) and
// dice (built in too: a press rolls the dice, the words flash each number while
// it is spoken; random never rolls them). New sub-modes are just a new
// "submode" value in the files. Sub-modes in the config's "notRandom" (party's
// whole songs) are left out of random.
//
// A sub-mode may have a house scene ("scenes": {"party": {"on": "party_on",
// "off": "party_off"}}, Home Assistant scripts by their Home tab keys), switched
// on or off on the page (kept in NVS): when on, the first press in the sub-mode
// runs the "on" script as its variant starts, and the "off" script runs when the
// sub-mode is left, on a long press, or "stop" / "party off" by voice. The scene
// is separate from the variants: songs come and go under it. The scene can
// also switch a light (or switch) on, and off after, and run an HA scene: both
// chosen and switched on the page's Mode tab.
//
// In a one-shot sub-mode a press runs the pinned variant, else steps through
// the enabled variants in order (sub-modes listed in the config's "cycle") or
// in a shuffled bag (each heard once before any repeats). In "random" the bag
// holds every enabled one-shot variant of every sub-mode, weighted. Which
// variants are enabled, pinned and weighted, and the selector, are kept in NVS
// and set from the web page (REST modes/tree and modes/select).
//
// Actions are JSON files: a name, a description and a list of steps - play (a
// clip), synth (notes, glides, chords), leds (a pattern with parameters on the
// words), home (a Home Assistant script), wait, say (text to speech), script (a
// MicroPython file), stopAll. Every step is a device action or a JSON command
// to another device, the same path the dashboard and scripts use, so an action
// needs no firmware change.
//
// Plan: devdocs/panic-button-plan.md section 4
//
////////////////////////////////////////////////////////////////////////////////

#pragma once

#include <vector>
#include "RaftDevice.h"
#include "RaftJsonNVS.h"
#include "APISourceInfo.h"

class PanicButtonSynth;
class RestAPIEndpointManager;

class PanicButtonModes : public RaftDevice
{
public:
    PanicButtonModes(const char* pDeviceClassName, const char* pConfigStr);
    virtual ~PanicButtonModes();

    static RaftDevice* create(const char* pClassName, const char* pDevConfigJson)
    {
        return new PanicButtonModes(pClassName, pDevConfigJson);
    }

    // RaftDevice overrides
    virtual void setup() override;
    virtual void loop() override;
    virtual void addRestAPIEndpoints(RestAPIEndpointManager& endpointManager) override;
    virtual String getStatusJSON() const override;
    virtual std::vector<uint8_t> getStatusBinary() const override;
    virtual String getDebugJSON(bool includeBraces) const override;
    virtual uint32_t getDeviceInfoTimestampMs(bool includeElemOnlineStatusChanges, bool includePollDataUpdates) const override;
    virtual bool getDeviceTypeRecord(DeviceTypeRecordDynamic& devTypeRec) const override;
    virtual String getConfiguredDeviceType() const override { return "PanicButtonModes"; }
    virtual RaftRetCode sendCmdBinary(uint32_t formatCode, const uint8_t* pData, uint32_t dataLen) override;
    virtual RaftRetCode sendCmdJSON(const char* jsonCmd) override;
    virtual double getNamedValue(const char* pParam, bool& isFresh) const override;

    // Commands (actions)
    static constexpr uint8_t CMD_MODE = 0x01;       // mode (0 random, then the sub-modes in order)
    static constexpr uint8_t CMD_NEXT_MODE = 0x02;  // -
    static constexpr uint8_t CMD_PRESS = 0x03;      // - (as if the button were pressed)
    static constexpr uint8_t CMD_RUN = 0x04;        // action number (1..N)
    static constexpr uint8_t CMD_STOP = 0x05;       // -
    static constexpr uint8_t CMD_GESTURE = 0x06;    // 1 press, 2 double, 3 long, 4 very long

    enum Kind : uint8_t { KIND_ONESHOT = 0, KIND_TOGGLE, KIND_REQUEST, KIND_DICE };
    enum Gesture : uint8_t { GESTURE_NONE = 0, GESTURE_PRESS, GESTURE_DOUBLE, GESTURE_LONG, GESTURE_SETUP };

private:
    // Config
    String _lightDevice = "light";
    uint32_t _pressBit = 2;
    String _powerDevice = "power";
    String _synthDevice = "synth";
    String _ledsDevice = "leds";
    String _ledsSeg = "words";
    String _voiceDevice = "voice";
    String _micDevice = "mic";
    bool _wakeAlways = false;           // the wake word starts a request in any sub-mode, not only voice
    double _lastWakeCount = 0;          // the mic's wake count last seen
    bool _wakeSeen = false;
    uint32_t _lastWakeCheckMs = 0;
    void checkWake(uint32_t nowMs);
    String _actionsDir = "/local/actions";
    uint32_t _pressMaxMs = 600;
    uint32_t _doubleMs = 350;
    uint32_t _longMs = 1500;
    uint32_t _setupMs = 8000;
    uint32_t _stuckMs = 10000;
    uint32_t _pubMs = 200;
    bool _announce = true;
    bool _instantPress = true;          // a press in a one-shot mode acts on release, not after the double-press window
    String _defaultMode = "random";
    std::vector<String> _cycleSubModes;         // sub-modes that step through their variants in order (default: panic)
    std::vector<String> _notRandomSubModes;     // sub-modes random leaves out (party: whole songs)
    String _lowBattName, _batteryName, _offlineName, _setupName;
    // Folders of songs, each WAV a variant of the sub-mode ("folders": {"party": "/sd/party"}); the card mounts after
    // setup, so they are read again a few times until every folder has been seen
    struct SongFolder { String submode; String dir; };
    std::vector<SongFolder> _songFolders;
    bool _foldersLoaded = false;
    uint32_t _foldersRetries = 0;
    bool loadFolderVariants();
    static constexpr uint32_t SONG_TIMEOUT_S = 1200;
    // House scenes per sub-mode ("scenes": {"party": {"on": "party_on", "off": "party_off", "en": 1}})
    // also a light (or switch) switched on with it and off after, and an HA scene run with it, each chosen and
    // switched on the page ("light": "light.party", "lightEn": 1, "haScene": "scene.disco", "haSceneEn": 1)
    struct SceneCfg { String submode; String on; String off; bool en = true; String light; bool lightEn = false;
                      String haScene; bool haSceneEn = false; };
    std::vector<SceneCfg> _sceneCfgs;
    String _sceneSub;                   // the sub-mode whose scene is on ("" none; kept in NVS)
    void sceneStart(const String& submode);
    void sceneEnd();

    // Actions (every file in actionsDir; those with a submode are variants)
    struct ActionDef
    {
        String name;
        String desc;
        String submode;                 // "" for roles (battery, setup) and plain actions
        String title;                   // the variant's display name ("variant" in the file; else the name)
        bool keep = false;              // leave the lights and sound as the action left them
        bool toggle = false;            // has "on" and "off" step lists
        bool request = false;           // a voice request (the steps are not run)
        bool randomOk = false;          // a request variant that random may pick
        uint32_t weight = 1;            // in random's bag (the file's "w", else 1; the page may change it)
        uint32_t defWeight = 1;         // the file's weight: only a weight that differs from it is saved
        int ord = 1000;                 // order within its sub-mode (the file's "ord")
        bool enabled = true;            // from NVS
        char* pJson = nullptr;          // the file's text, in PSRAM (steps and needsClips are read from it)
        uint32_t numSteps = 0;
        bool available = true;          // its clips exist
    };
    std::vector<ActionDef> _actions;
    int findAction(const String& name) const;
    void checkActionClips();
    bool _clipsChecked = false;
    uint32_t _clipsCheckedCount = 0;
    void loadActions();
    bool loadActionFile(const String& path);
    bool loadActionJson(const char* pText, size_t len, const String& stem);
    static constexpr uint32_t MAX_ACTIONS = 80;
    int _lowBattAct = -1, _batteryAct = -1, _offlineAct = -1, _setupAct = -1;

    // The tree: sub-modes in display order, each with its variants (action indices) in order
    struct SubMode
    {
        String name;
        Kind kind = KIND_ONESHOT;
        bool cycle = false;             // step through in order (else a shuffled bag)
        bool inRandom = true;           // random may pick its variants (not party's songs)
        bool hasScene = false;          // it has a house scene (in the config's "scenes")
        String sceneOn, sceneOff;       // its house scene's scripts ("" none)
        bool sceneEn = false;           // the scripts are run (the page switches it; kept in NVS)
        String light;                   // a light or switch on with the scene, off after ("" none; NVS)
        bool lightEn = false;
        String haScene;                 // an HA scene run with it ("" none; NVS)
        bool haSceneEn = false;
        // Anything of the scene to do
        bool sceneWanted() const
        {
            return (sceneEn && sceneOn.length()) || (lightEn && light.length()) || (haSceneEn && haScene.length());
        }
        String pinned;                  // a variant name, or "" for all of them
        std::vector<int> variants;
        std::vector<int> bag;           // one-shot: the variants not yet heard this round
        uint32_t cycleIdx = 0;
    };
    std::vector<SubMode> _subModes;
    void buildTree();
    int findSubMode(const String& name) const;
    bool usable(int action) const { return (action >= 0) && ((uint32_t)action < _actions.size()) && _actions[action].available && _actions[action].enabled; }
    int pickFromBag(std::vector<int>& bag, const std::vector<int>& pool);
    static const char* kindName(Kind kind);

    // Selection: -1 random, else an index into _subModes; the toggle variant that is on
    int _sel = -1;
    int _toggleOnAct = -1;
    std::vector<int> _randomBag;
    int _lastRun = -1;
    RaftJsonNVS _saved{"panicmodes"};
    String selName() const;
    void setSel(int sel, bool announce);
    void applyIdlePattern();
    void resumeToggleLights();
    void saveState();
    void applySaved();
    void randomPress();
    void subModePress(SubMode& sm);
    void toggleOn(int action);
    void toggleOff();
    void voiceAsk();
    void nextMode(bool announce);

    // Commands for the button heard by the voice assistant service ({"voice": {"text", "intent"}} from the voice
    // device); the last one for the status
    bool voiceIntent(const RaftJson& v);
    String _voiceHeard;
    String _voiceIntent;
    void tellVoiceModes();
    String _voiceModesTold;

    // Dice: how many (the page sets it, kept in NVS), the last roll, and the roll itself (a rattle, then each
    // number spoken from the clips one..six, the words flashing it)
    uint32_t _diceDefault = 1;
    uint32_t _diceCount = 1;
    std::vector<uint8_t> _diceLast;
    static constexpr uint32_t MAX_DICE = 6;
    void rollDice();
    bool clipKnown(const char* pName) const;
    String diceJson() const;

    // Gestures from the light device's pressed bit
    bool _pressed = false;
    uint32_t _pressStartMs = 0;
    uint32_t _lastReleaseMs = 0;
    uint32_t _clickCount = 0;
    bool _longFired = false;
    bool _setupFired = false;
    bool _stuck = false;
    uint32_t _presses = 0;
    Gesture _lastGesture = GESTURE_NONE;
    // An instant press (acted on at release) that a second click turns into a double press: what it took from its
    // sub-mode (-1 random, -2 none) is given back so the order or the bag is as it was
    bool _pressFired = false;
    int _undoSub = -2;
    int _undoAct = -1;
    bool _undoCycle = false;
    bool instantPressOk() const;
    void undoPress();
    void readButton(uint32_t nowMs);
    void onGesture(Gesture gesture);
    void onPress();

    // Other devices
    PanicButtonSynth* _pSynth = nullptr;
    RaftDevice* _pLeds = nullptr;
    RaftDevice* _pVoice = nullptr;
    void findDevices();
    double devValue(const String& device, const char* pParam, bool& valid) const;
    bool voiceBusy() const;
    bool _voiceWasBusy = false;
    bool homeOnline() const;
    void synthAction(const char* pAction, const String& value);
    void ledsCmd(const String& jsonBody);

    // Power state (low battery and critical run their actions)
    uint32_t _lastPowerCheckMs = 0;
    int _lastPowerState = -1;
    bool _standby = false;              // the power device's standby: no idle pattern (the LEDs are dark)
    bool _lowBattDone = false;
    bool _lowBattPending = false;       // low battery came while something ran: the hint waits for quiet
    bool _batteryDone = false;

    // The sequencer
    int _runAction = -1;                // action running (-1 none)
    uint32_t _stepIdx = 0;
    bool _stepStarted = false;
    uint32_t _stepStartMs = 0;
    uint32_t _waitUntilMs = 0;
    uint32_t _stepTimeoutMs = 0;
    bool _runKeep = false;
    bool _abortToOffline = false;
    std::vector<String> _tempSteps;
    bool _runningTemp = false;
    String _tempName;                   // what a temp run is (dice), for the page
    uint32_t _actionsRun = 0;
    enum WaitKind : uint8_t { WAIT_NONE = 0, WAIT_TIME, WAIT_CLIP, WAIT_HOME, WAIT_VOICE, WAIT_NOTES };
    WaitKind _waitKind = WAIT_NONE;
    // Synth note sequences
    struct Note { uint8_t note; uint16_t ms; bool glide; };
    std::vector<Note> _notes;
    uint32_t _noteIdx = 0;
    uint32_t _noteEndMs = 0;
    uint32_t _noteRepeat = 0;
    bool _noteSounding = false;
    uint8_t _noteCurrent = 0;
    // Home requests
    uint32_t _homeReqId = 0;
    volatile bool _homeDone = false;
    volatile bool _homeOk = false;
    bool _homeRequired = true;
    void startAction(int action);
    void startActionSteps(int action, const char* pStepsKey, bool keep);
    void startSteps(const std::vector<String>& steps, bool keep);
    void stopAction(bool restoreIdle);
    void serviceSequencer(uint32_t nowMs);
    bool beginStep(const String& stepJson, uint32_t nowMs);
    bool stepLeds(const RaftJsonIF& step);
    bool stepSynth(const RaftJsonIF& step, uint32_t nowMs);
    void serviceNotes(uint32_t nowMs);
    void endAction();
    void runOffline();

    // Published status
    std::vector<uint8_t> _status;
    uint32_t _statusChangeMs = 0;
    uint32_t _lastStatusCheckMs = 0;
    void formStatus(std::vector<uint8_t>& status) const;
    static constexpr uint32_t STATUS_LEN = 8;

    // REST (for the web page)
    RaftRetCode apiModes(const String& reqStr, String& respStr, const APISourceInfo& sourceInfo);
    RaftRetCode apiActions(const String& reqStr, String& respStr, const APISourceInfo& sourceInfo);
    RaftRetCode apiStatus(const String& reqStr, String& respStr, const APISourceInfo& sourceInfo);
    RaftRetCode apiTree(const String& reqStr, String& respStr, const APISourceInfo& sourceInfo);
    RaftRetCode apiSelect(const String& reqStr, String& respStr, const APISourceInfo& sourceInfo);
    String treeJson() const;
    bool _idleShown = false;
    uint32_t _actionsRetries = 0;       // the file system may mount after setup: the action files are re-read

    static constexpr const char* MODULE_PREFIX = "PanicButtonModes";
};
