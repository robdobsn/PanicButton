////////////////////////////////////////////////////////////////////////////////
//
// PanicButtonModes.cpp
//
// The panic button's mode engine - see PanicButtonModes.h
//
////////////////////////////////////////////////////////////////////////////////

#include "PanicButtonModes.h"
#include <algorithm>
#include <cmath>
#include <cstring>
#include <ctype.h>
#include <dirent.h>
#include "RaftUtils.h"
#include "RaftJson.h"
#include "DeviceManager.h"
#include "DeviceTypeRecordDynamic.h"
#include "RestAPIEndpointManager.h"
#include "SysManagerIF.h"
#include "PanicButtonSynth.h"
#include "HomeLink.h"
#include "esp_random.h"
#include "esp_heap_caps.h"

// Sub-modes are listed in this order first (then any others alphabetically); the double press steps through them
static const char* const PREFERRED_ORDER[] = {"panic", "party", "fun", "cars", "voice", "dice"};
static const char* const VOICE_SUBMODE = "voice";
static const char* const DICE_SUBMODE = "dice";
// The spoken numbers (clips in flash, made with Piper: devdocs/tools/clips.py)
static const char* const NUMBER_CLIPS[] = {"one", "two", "three", "four", "five", "six"};
static const char* const ROLL_CLIP = "diceroll";     // dice tumbling on wood; without it a chip-tune rattle

/////////////////////////////////////////////////////////////////////////////////////////////////////////////////
PanicButtonModes::PanicButtonModes(const char* pDeviceClassName, const char* pConfigStr)
    : RaftDevice(pDeviceClassName, pConfigStr)
{
}

PanicButtonModes::~PanicButtonModes()
{
}

const char* PanicButtonModes::kindName(Kind kind)
{
    return kind == KIND_TOGGLE ? "toggle" : kind == KIND_REQUEST ? "request" : kind == KIND_DICE ? "dice" : "oneshot";
}

String PanicButtonModes::selName() const
{
    return ((_sel >= 0) && ((uint32_t)_sel < _subModes.size())) ? _subModes[_sel].name : String("random");
}

int PanicButtonModes::findSubMode(const String& name) const
{
    for (uint32_t i = 0; i < _subModes.size(); i++)
        if (_subModes[i].name.equalsIgnoreCase(name))
            return i;
    return -1;
}

/////////////////////////////////////////////////////////////////////////////////////////////////////////////////
/// @brief Setup: config, the action files, the tree, the saved selection
void PanicButtonModes::setup()
{
    RaftDevice::setup();
    _lightDevice = deviceConfig.getString("light", _lightDevice.c_str());
    _pressBit = deviceConfig.getLong("pressBit", _pressBit);
    _powerDevice = deviceConfig.getString("power", _powerDevice.c_str());
    _synthDevice = deviceConfig.getString("synth", _synthDevice.c_str());
    _ledsDevice = deviceConfig.getString("leds", _ledsDevice.c_str());
    _ledsSeg = deviceConfig.getString("ledsSeg", _ledsSeg.c_str());
    _voiceDevice = deviceConfig.getString("voice", _voiceDevice.c_str());
    _micDevice = deviceConfig.getString("mic", _micDevice.c_str());
    _actionsDir = deviceConfig.getString("actionsDir", _actionsDir.c_str());
    _pressMaxMs = deviceConfig.getLong("pressMaxMs", _pressMaxMs);
    _doubleMs = deviceConfig.getLong("doubleMs", _doubleMs);
    _longMs = deviceConfig.getLong("longMs", _longMs);
    _setupMs = deviceConfig.getLong("setupMs", _setupMs);
    _stuckMs = deviceConfig.getLong("stuckMs", _stuckMs);
    _pubMs = std::clamp<uint32_t>(deviceConfig.getLong("pubMs", _pubMs), 50, 5000);
    _announce = deviceConfig.getBool("announce", _announce);
    _instantPress = deviceConfig.getBool("instantPress", _instantPress);
    _wakeAlways = deviceConfig.getBool("wakeAlways", _wakeAlways);
    _defaultMode = deviceConfig.getString("mode", "random");
    _diceDefault = std::clamp<long>(deviceConfig.getLong("dice", 1), 1, MAX_DICE);

    // Sub-modes that cycle in order (the rest shuffle)
    std::vector<String> elems;
    if (deviceConfig.getArrayElems("cycle", elems))
        _cycleSubModes = elems;
    else
        _cycleSubModes.push_back("panic");
    elems.clear();
    deviceConfig.getArrayElems("notRandom", elems);
    _notRandomSubModes = elems;
    // Song folders and house scenes, keyed by sub-mode
    std::vector<String> keys;
    if (deviceConfig.getKeys("folders", keys))
        for (auto& key : keys)
        {
            SongFolder f;
            f.submode = key;
            f.submode.toLowerCase();
            f.dir = deviceConfig.getString(("folders/" + key).c_str(), "");
            if (f.dir.length())
                _songFolders.push_back(f);
        }
    keys.clear();
    if (deviceConfig.getKeys("scenes", keys))
        for (auto& key : keys)
        {
            SceneCfg s;
            s.submode = key;
            s.submode.toLowerCase();
            s.on = deviceConfig.getString(("scenes/" + key + "/on").c_str(), "");
            s.off = deviceConfig.getString(("scenes/" + key + "/off").c_str(), "");
            s.en = deviceConfig.getBool(("scenes/" + key + "/en").c_str(), true);
            s.light = deviceConfig.getString(("scenes/" + key + "/light").c_str(), "");
            s.lightEn = deviceConfig.getBool(("scenes/" + key + "/lightEn").c_str(), false);
            s.haScene = deviceConfig.getString(("scenes/" + key + "/haScene").c_str(), "");
            s.haSceneEn = deviceConfig.getBool(("scenes/" + key + "/haSceneEn").c_str(), false);
            _sceneCfgs.push_back(s);
        }
    _lowBattName = deviceConfig.getString("lowBatt", "lowbatt");
    _batteryName = deviceConfig.getString("battery", "battery");
    _offlineName = deviceConfig.getString("offline", "cantreach");
    _setupName = deviceConfig.getString("setup", "setup");

    loadActions();
    buildTree();

    formStatus(_status);
    _statusChangeMs = millis();
    LOG_I(MODULE_PREFIX, "setup mode %s on %s actions %d submodes %d light %s bit %d press<%dms double<%dms long %dms setup %dms",
                selName().c_str(), (_toggleOnAct >= 0) ? _actions[_toggleOnAct].name.c_str() : "-", (int)_actions.size(),
                (int)_subModes.size(), _lightDevice.c_str(), (int)_pressBit, (int)_pressMaxMs, (int)_doubleMs, (int)_longMs, (int)_setupMs);
}

/////////////////////////////////////////////////////////////////////////////////////////////////////////////////
/// @brief Actions: every *.json in actionsDir
void PanicButtonModes::loadActions()
{
    for (auto& a : _actions)
        if (a.pJson)
            heap_caps_free(a.pJson);
    _actions.clear();
    DIR* pDir = opendir(_actionsDir.c_str());
    if (!pDir)
    {
        LOG_W(MODULE_PREFIX, "loadActions no folder %s (not mounted yet?)", _actionsDir.c_str());
        return;
    }
    std::vector<String> files;
    struct dirent* pEnt;
    while ((pEnt = readdir(pDir)) != nullptr)
    {
        String name(pEnt->d_name);
        if (name.endsWith(".json"))
            files.push_back(name);
    }
    closedir(pDir);
    std::sort(files.begin(), files.end(), [](const String& a, const String& b) { return strcmp(a.c_str(), b.c_str()) < 0; });
    for (auto& f : files)
    {
        if (_actions.size() >= MAX_ACTIONS)
            break;
        loadActionFile(_actionsDir + "/" + f);
    }
    _foldersLoaded = loadFolderVariants();
    String names;
    for (auto& a : _actions)
        names += (names.length() ? "," : "") + a.name;
    LOG_I(MODULE_PREFIX, "loadActions %d: %s", (int)_actions.size(), names.c_str());
    // The clips these need are checked (again) on the next loop
    _clipsChecked = false;
}

bool PanicButtonModes::loadActionFile(const String& path)
{
    FILE* pFile = fopen(path.c_str(), "rb");
    if (!pFile)
        return false;
    fseek(pFile, 0, SEEK_END);
    long len = ftell(pFile);
    fseek(pFile, 0, SEEK_SET);
    if ((len <= 0) || (len > 6000))
    {
        fclose(pFile);
        LOG_W(MODULE_PREFIX, "action file %s too long (%ld)", path.c_str(), len);
        return false;
    }
    std::vector<char> text(len + 1, 0);
    size_t got = fread(text.data(), 1, len, pFile);
    fclose(pFile);
    int slash = path.lastIndexOf('/');
    String stem = path.substring(slash + 1);
    stem = stem.substring(0, stem.length() - 5);
    return loadActionJson(text.data(), got, stem);
}

/// @brief An action from its JSON text (a file's, or one made for a song); the name defaults to the stem
bool PanicButtonModes::loadActionJson(const char* pText, size_t len, const String& stem)
{
    // The text lives in PSRAM (internal heap is scarce); steps are parsed from it when the action runs
    char* pJson = (char*)heap_caps_malloc(len + 1, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (!pJson)
        pJson = (char*)malloc(len + 1);
    if (!pJson)
        return false;
    memcpy(pJson, pText, len);
    pJson[len] = 0;
    RaftJson json(pJson, false);
    ActionDef def;
    def.name = json.getString("name", stem.c_str());
    def.desc = json.getString("desc", "");
    def.submode = json.getString("submode", "");
    def.submode.toLowerCase();
    def.title = json.getString("variant", def.name.c_str());
    def.keep = json.getBool("keep", false);
    def.request = json.getBool("request", false);
    def.randomOk = json.getBool("randomOk", false);
    def.weight = std::clamp<long>(json.getLong("w", 1), 1, 20);
    def.defWeight = def.weight;
    def.ord = json.getLong("ord", 1000);
    int arrayLen = 0;
    def.numSteps = (json.getType("steps", arrayLen) == RaftJsonIF::RAFT_JSON_ARRAY) ? arrayLen : 0;
    int onLen = 0;
    def.toggle = (json.getType("on", onLen) == RaftJsonIF::RAFT_JSON_ARRAY) && (onLen > 0);
    if (((def.numSteps == 0) && !def.toggle && !def.request) || (findAction(def.name) >= 0))
    {
        LOG_W(MODULE_PREFIX, "action %s %s", def.name.c_str(), def.numSteps ? "defined twice" : "has no steps");
        heap_caps_free(pJson);
        return false;
    }
    def.pJson = pJson;
    _actions.push_back(def);
    return true;
}

/// @brief The song folders: each WAV a variant of the folder's sub-mode that plays it whole, the words on the beat.
///        Titles (and lengths) come from the folder's tracks.json (clips.py rebuild --party-out), else the file name.
///        True when every folder could be read (the card may not be mounted yet)
bool PanicButtonModes::loadFolderVariants()
{
    bool allSeen = true;
    for (auto& f : _songFolders)
    {
        DIR* pDir = opendir(f.dir.c_str());
        if (!pDir)
        {
            allSeen = false;
            continue;
        }
        std::vector<String> songs;
        struct dirent* pEnt;
        while ((pEnt = readdir(pDir)) != nullptr)
        {
            String name(pEnt->d_name);
            if (name.endsWith(".wav") || name.endsWith(".WAV"))
                songs.push_back(name.substring(0, name.length() - 4));
        }
        closedir(pDir);
        std::sort(songs.begin(), songs.end(), [](const String& a, const String& b) { return strcmp(a.c_str(), b.c_str()) < 0; });
        String tracksText = "{}";
        FILE* pFile = fopen((f.dir + "/tracks.json").c_str(), "rb");
        if (pFile)
        {
            fseek(pFile, 0, SEEK_END);
            long len = ftell(pFile);
            fseek(pFile, 0, SEEK_SET);
            if ((len > 0) && (len < 32000))
            {
                std::vector<char> text(len + 1, 0);
                fread(text.data(), 1, len, pFile);
                tracksText = text.data();
            }
            fclose(pFile);
        }
        RaftJson tracks(tracksText.c_str(), false);
        uint32_t added = 0;
        for (auto& stem : songs)
        {
            if (_actions.size() >= MAX_ACTIONS)
                break;
            String title = tracks.getString((stem + "/title").c_str(), stem.c_str());
            uint32_t secs = (uint32_t)tracks.getDouble((stem + "/seconds").c_str(), 0);
            String desc = secs ? (String(secs / 60) + ":" + (secs % 60 < 10 ? "0" : "") + String(secs % 60)) : String("");
            String json = R"({"name":")" + stem + R"(","variant":")" + Raft::escapeString(title.c_str(), true) +
                          R"(","desc":")" + desc + R"(","submode":")" + f.submode + R"(","steps":[)"
                          R"({"leds":{"pattern":"beat","colour":"ffffff","rateMs":470,"onMs":100}},)"
                          R"({"play":")" + f.dir + "/" + stem + R"(.wav","timeoutS":)" + String(SONG_TIMEOUT_S) + "}]}";
            if (loadActionJson(json.c_str(), json.length(), stem))
                added++;
        }
        LOG_I(MODULE_PREFIX, "%s: %d songs from %s", f.submode.c_str(), (int)added, f.dir.c_str());
    }
    return allSeen;
}

/// @brief Actions whose clips are missing are left out (checked once the synth has scanned its folders)
void PanicButtonModes::checkActionClips()
{
    if (!_pSynth)
        return;
    // Before the synth's first scan (the file systems mount after setup) every clip is "missing": no point warning then
    bool scanned = _pSynth->clipNames().size() > 0;
    uint32_t leftOut = 0;
    for (auto& a : _actions)
    {
        a.available = true;
        std::vector<String> needs;
        RaftJson(a.pJson, false).getArrayElems("needsClips", needs);
        for (auto& clip : needs)
            if (_pSynth->clipNumber(clip) == 0)
            {
                a.available = false;
                leftOut++;
                if (scanned)
                    LOG_W(MODULE_PREFIX, "action %s needs clip %s which isn't in the clips folder: left out", a.name.c_str(), clip.c_str());
            }
    }
    if (!scanned && leftOut)
        LOG_I(MODULE_PREFIX, "clips not scanned yet: %d actions wait for them", (int)leftOut);
    _clipsChecked = true;
}

int PanicButtonModes::findAction(const String& name) const
{
    for (uint32_t i = 0; i < _actions.size(); i++)
        if (_actions[i].name.equalsIgnoreCase(name))
            return i;
    return -1;
}

/////////////////////////////////////////////////////////////////////////////////////////////////////////////////
/// @brief The tree from the actions' submode keys (voice is built in), then the saved selection on top
void PanicButtonModes::buildTree()
{
    _subModes.clear();
    _randomBag.clear();
    _toggleOnAct = -1;
    _sel = -1;

    // Sub-modes from the variants
    for (uint32_t i = 0; i < _actions.size(); i++)
    {
        const ActionDef& a = _actions[i];
        if (a.submode.length() == 0)
            continue;
        int smIdx = findSubMode(a.submode);
        if (smIdx < 0)
        {
            SubMode sm;
            sm.name = a.submode;
            sm.kind = a.toggle ? KIND_TOGGLE : a.request ? KIND_REQUEST : KIND_ONESHOT;
            for (auto& c : _cycleSubModes)
                if (c.equalsIgnoreCase(sm.name))
                    sm.cycle = true;
            _subModes.push_back(sm);
            smIdx = _subModes.size() - 1;
        }
        _subModes[smIdx].variants.push_back(i);
    }
    // Voice is a sub-mode even with no variant files (the voice device is the variant)
    if (_voiceDevice.length() && (findSubMode(VOICE_SUBMODE) < 0))
    {
        SubMode sm;
        sm.name = VOICE_SUBMODE;
        sm.kind = KIND_REQUEST;
        _subModes.push_back(sm);
    }
    // Dice is built in too (the page says how many)
    if (findSubMode(DICE_SUBMODE) < 0)
    {
        SubMode sm;
        sm.name = DICE_SUBMODE;
        sm.kind = KIND_DICE;
        _subModes.push_back(sm);
    }
    // Order: the preferred list first, then the rest alphabetically; variants by ord then name
    auto rank = [](const String& name) {
        for (uint32_t i = 0; i < sizeof(PREFERRED_ORDER) / sizeof(PREFERRED_ORDER[0]); i++)
            if (name.equalsIgnoreCase(PREFERRED_ORDER[i]))
                return (int)i;
        return 100;
    };
    std::sort(_subModes.begin(), _subModes.end(), [&](const SubMode& a, const SubMode& b) {
        int ra = rank(a.name), rb = rank(b.name);
        return (ra != rb) ? (ra < rb) : (strcmp(a.name.c_str(), b.name.c_str()) < 0);
    });
    for (auto& sm : _subModes)
    {
        std::sort(sm.variants.begin(), sm.variants.end(), [&](int a, int b) {
            return (_actions[a].ord != _actions[b].ord) ? (_actions[a].ord < _actions[b].ord) : (strcmp(_actions[a].name.c_str(), _actions[b].name.c_str()) < 0);
        });
        for (auto& n : _notRandomSubModes)
            if (n.equalsIgnoreCase(sm.name))
                sm.inRandom = false;
        for (auto& s : _sceneCfgs)
            if (s.submode.equalsIgnoreCase(sm.name))
            {
                sm.hasScene = true;
                sm.sceneOn = s.on;
                sm.sceneOff = s.off;
                sm.sceneEn = s.en && s.on.length();
                sm.light = s.light;
                sm.lightEn = s.lightEn;
                sm.haScene = s.haScene;
                sm.haSceneEn = s.haSceneEn;
            }
    }

    // Roles
    _lowBattAct = findAction(_lowBattName);
    _batteryAct = findAction(_batteryName);
    _offlineAct = findAction(_offlineName);
    _setupAct = findAction(_setupName);

    applySaved();
    String list;
    for (auto& sm : _subModes)
        list += (list.length() ? " " : "") + sm.name + "(" + String(sm.variants.size()) + (sm.cycle ? ",cycle" : "") + ")";
    LOG_I(MODULE_PREFIX, "tree: %s", list.c_str());
}

/// @brief The saved selection (NVS): mode, the toggle variant on, pins, disabled variants, weights, cycle flags
void PanicButtonModes::applySaved()
{
    String modeStr = _saved.getString("mode", _defaultMode.c_str());
    _sel = findSubMode(modeStr);        // -1 for random (or an unknown sub-mode)
    String onName = _saved.getString("on", "");
    int onIdx = onName.length() ? findAction(onName) : -1;
    _toggleOnAct = ((onIdx >= 0) && _actions[onIdx].toggle) ? onIdx : -1;
    _diceCount = std::clamp<long>(_saved.getLong("dice", _diceDefault), 1, MAX_DICE);
    for (auto& sm : _subModes)
    {
        sm.pinned = _saved.getString(("pin/" + sm.name).c_str(), "");
        if (sm.pinned.length() && (findAction(sm.pinned) < 0))
            sm.pinned = "";
        if (_saved.contains(("cyc/" + sm.name).c_str()))
            sm.cycle = _saved.getBool(("cyc/" + sm.name).c_str(), sm.cycle);
        if (sm.sceneOn.length() && _saved.contains(("scn/" + sm.name).c_str()))
            sm.sceneEn = _saved.getBool(("scn/" + sm.name).c_str(), sm.sceneEn);
        if (sm.hasScene)
        {
            if (_saved.contains(("hl/" + sm.name).c_str()))
                sm.light = _saved.getString(("hl/" + sm.name).c_str(), sm.light.c_str());
            if (_saved.contains(("hle/" + sm.name).c_str()))
                sm.lightEn = _saved.getBool(("hle/" + sm.name).c_str(), sm.lightEn);
            if (_saved.contains(("hs/" + sm.name).c_str()))
                sm.haScene = _saved.getString(("hs/" + sm.name).c_str(), sm.haScene.c_str());
            if (_saved.contains(("hse/" + sm.name).c_str()))
                sm.haSceneEn = _saved.getBool(("hse/" + sm.name).c_str(), sm.haSceneEn);
        }
    }
    // A scene left on before a restart stays on (the house kept it) so a long press can still end it
    _sceneSub = _saved.getString("scene", "");
    if (_sceneSub.length() && (findSubMode(_sceneSub) < 0))
        _sceneSub = "";
    std::vector<String> off;
    _saved.getArrayElems("off", off);
    for (auto& name : off)
    {
        int idx = findAction(name);
        if (idx >= 0)
            _actions[idx].enabled = false;
    }
    std::vector<String> wKeys;
    if (_saved.getKeys("w", wKeys))
        for (auto& key : wKeys)
        {
            int idx = findAction(key);
            if (idx >= 0)
                _actions[idx].weight = std::clamp<long>(_saved.getLong(("w/" + key).c_str(), 1), 1, 20);
        }
}

void PanicButtonModes::saveState()
{
    String json = R"({"mode":")" + selName() + R"(","on":")" + ((_toggleOnAct >= 0) ? _actions[_toggleOnAct].name : String("")) + "\"";
    String pins, cycs, scns, hl, hle, hs, hse;
    for (auto& sm : _subModes)
    {
        if (sm.hasScene)
        {
            String sep = hl.length() ? "," : "";
            hl += sep + "\"" + sm.name + "\":\"" + sm.light + "\"";
            hle += sep + "\"" + sm.name + "\":" + String(sm.lightEn ? 1 : 0);
            hs += sep + "\"" + sm.name + "\":\"" + sm.haScene + "\"";
            hse += sep + "\"" + sm.name + "\":" + String(sm.haSceneEn ? 1 : 0);
        }
        if (sm.pinned.length())
            pins += String(pins.length() ? "," : "") + "\"" + sm.name + "\":\"" + sm.pinned + "\"";
        bool cycleDefault = false;
        for (auto& c : _cycleSubModes)
            if (c.equalsIgnoreCase(sm.name))
                cycleDefault = true;
        if (sm.cycle != cycleDefault)
            cycs += String(cycs.length() ? "," : "") + "\"" + sm.name + "\":" + String(sm.cycle ? 1 : 0);
        if (sm.sceneOn.length())
            scns += String(scns.length() ? "," : "") + "\"" + sm.name + "\":" + String(sm.sceneEn ? 1 : 0);
    }
    if (scns.length())
        json += ",\"scn\":{" + scns + "}";
    if (hl.length())
        json += ",\"hl\":{" + hl + "},\"hle\":{" + hle + "},\"hs\":{" + hs + "},\"hse\":{" + hse + "}";
    if (_sceneSub.length())
        json += ",\"scene\":\"" + _sceneSub + "\"";
    String off, weights;
    for (auto& a : _actions)
    {
        if (a.submode.length() == 0)
            continue;
        if (!a.enabled)
            off += String(off.length() ? ",\"" : "\"") + a.name + "\"";
        // Weights are saved only where they differ from the file's: that is what applySaved() starts from
        if (a.weight != a.defWeight)
            weights += String(weights.length() ? "," : "") + "\"" + a.name + "\":" + String(a.weight);
    }
    if (pins.length())
        json += ",\"pin\":{" + pins + "}";
    if (cycs.length())
        json += ",\"cyc\":{" + cycs + "}";
    if (off.length())
        json += ",\"off\":[" + off + "]";
    if (weights.length())
        json += ",\"w\":{" + weights + "}";
    if (_diceCount != _diceDefault)
        json += ",\"dice\":" + String(_diceCount);
    json += "}";
    if (!_saved.setJsonDoc(json.c_str()))
        LOG_W(MODULE_PREFIX, "saveState failed");
}

/////////////////////////////////////////////////////////////////////////////////////////////////////////////////
/// @brief Other devices (looked up when first needed)
void PanicButtonModes::findDevices()
{
    if (!_pDeviceManager)
        return;
    if (!_pSynth)
    {
        RaftDevice* pDev = _pDeviceManager->getDevice(_synthDevice);
        if (pDev && (pDev->getDeviceClassName() == "PanicButtonSynth"))
        {
            _pSynth = static_cast<PanicButtonSynth*>(pDev);
            checkActionClips();
        }
    }
    if (!_pLeds)
        _pLeds = _pDeviceManager->getDevice(_ledsDevice);
    if (!_pVoice && _voiceDevice.length())
    {
        _pVoice = _pDeviceManager->getDevice(_voiceDevice);
        if (_pVoice)
            tellVoiceModes();
    }
}

double PanicButtonModes::devValue(const String& device, const char* pParam, bool& valid) const
{
    valid = false;
    if (!_pDeviceManager || (device.length() == 0))
        return 0;
    return _pDeviceManager->getNamedValue((device + "." + pParam).c_str(), valid);
}

bool PanicButtonModes::voiceBusy() const
{
    bool valid = false;
    double busy = devValue(_voiceDevice, "busy", valid);
    return valid && (busy != 0);
}

bool PanicButtonModes::homeOnline() const
{
    HomeLink* pHome = HomeLink::instance();
    return pHome && pHome->homeReady();
}

/// @brief Keep the voice device told of the sub-mode names and the current one (for the assistant service's grammar)
void PanicButtonModes::tellVoiceModes()
{
    if (!_pVoice)
        return;
    String names = "random";
    for (auto& sm : _subModes)
        names += "," + sm.name;
    String cmd = String(R"({"modes":")") + names + R"(","mode":")" + selName() + "\"}";
    if (cmd != _voiceModesTold)
    {
        _pVoice->sendCmdJSON(cmd.c_str());
        _voiceModesTold = cmd;
    }
}

/// @brief A command for the button heard by the assistant service: {"text": "...", "intent": {"kind": "mode", "mode": "party"}}
///        Kinds: mode (mode: a sub-mode name or random), next, query (nothing to do: the reply names the mode),
///        party (on: true/false), stop, dice (count: 1-6 optional, roll: true/false), volume (level: 1-10, or step:
///        +n/-n, or query: true). True if acted on
bool PanicButtonModes::voiceIntent(const RaftJson& v)
{
    RaftJson intent(v.getString("intent", "{}"));
    String kind = intent.getString("kind", "");
    String mode = intent.getString("mode", "");
    _voiceHeard = v.getString("text", "");
    _voiceIntent = kind + (mode.length() ? (":" + mode) : String(""));
    bool ok = true;
    if (kind == "mode")
    {
        int sel = -1;
        if (!mode.equalsIgnoreCase("random"))
        {
            sel = findSubMode(mode);
            if (sel < 0)
                ok = false;
        }
        if (ok)
        {
            stopAction(false);
            setSel(sel, false);
        }
    }
    else if (kind == "next")
        nextMode(false);
    else if ((kind == "query") || (kind == "answer") || (kind == "tease") || (kind == "mood"))
        ok = true;         // answered (or not) by the assistant, or its mood changed; only the record of it is kept
    else if (kind == "party")
    {
        // Party on: the party sub-mode and a song (its scene with it, if switched on); off: the music stops and the
        // house goes back. A toggle sub-mode (an older party file) is turned on or off instead
        int party = findSubMode("party");
        for (uint32_t i = 0; (party < 0) && (i < _subModes.size()); i++)
            if (_subModes[i].kind == KIND_TOGGLE) party = (int)i;
        if (party < 0)
            ok = false;
        else if (intent.getBool("on", true))
        {
            bool isToggle = _subModes[party].kind == KIND_TOGGLE;
            if (!isToggle || (_toggleOnAct < 0))
            {
                stopAction(false);
                setSel(party, false);
                subModePress(_subModes[party]);
            }
        }
        else
        {
            stopAction(true);
            if (_toggleOnAct >= 0)
                toggleOff();
            sceneEnd();
        }
    }
    else if (kind == "stop")
    {
        stopAction(true);
        if (_toggleOnAct >= 0)
            toggleOff();
        sceneEnd();
    }
    else if (kind == "volume")
    {
        // Levels 1-10 are tenths of the synth's volume setting (its own cap and the battery's still apply); a step
        // moves from the level now, a query changes nothing (the reply says the level)
        bool valid = false;
        double pct = devValue(_synthDevice, "volume", valid);
        long level = valid ? std::clamp<long>(lround(pct / 10), 1, 10) : 5;
        if (intent.contains("level"))
            level = intent.getLong("level", level);
        else if (intent.contains("step"))
            level += intent.getLong("step", 0);
        else if (!intent.getBool("query", false))
            ok = false;
        level = std::clamp<long>(level, 1, 10);
        if (ok && !intent.getBool("query", false))
            synthAction("volume", String(level * 10));
        _voiceIntent += ":" + String(level);
    }
    else if (kind == "dice")
    {
        int dice = findSubMode(DICE_SUBMODE);
        if (dice < 0)
            ok = false;
        else
        {
            long count = intent.getLong("count", 0);
            if (count > 0)
            {
                _diceCount = std::clamp<long>(count, 1, MAX_DICE);
                saveState();
            }
            stopAction(false);
            setSel(dice, false);
            if (intent.getBool("roll", false))
                rollDice();
        }
    }
    else
        ok = false;
    LOG_I(MODULE_PREFIX, "voice: heard \"%s\" -> %s%s", _voiceHeard.c_str(), _voiceIntent.c_str(), ok ? "" : " (not understood)");
    if (!ok)
        _voiceIntent += " ?";
    return ok;
}

void PanicButtonModes::synthAction(const char* pAction, const String& value)
{
    if (!_pDeviceManager)
        return;
    std::vector<String> values;
    if (value.length())
        values.push_back(value);
    String err;
    if (_pDeviceManager->sendDeviceAction(_synthDevice, pAction, values, 0, &err) != RAFT_OK)
        LOG_W(MODULE_PREFIX, "synth %s %s failed %s", pAction, value.c_str(), err.c_str());
}

void PanicButtonModes::ledsCmd(const String& jsonBody)
{
    findDevices();
    if (!_pLeds)
        return;
    String cmd = "{" + jsonBody + "}";
    _pLeds->sendCmdJSON(cmd.c_str());
}

/////////////////////////////////////////////////////////////////////////////////////////////////////////////////
/// @brief Loop: the button, the power state, the voice device, the sequencer, status
void PanicButtonModes::loop()
{
    uint32_t nowMs = millis();
    findDevices();
    if (!_idleShown && (nowMs > 1500))
    {
        _idleShown = true;
        // A toggle left on before a restart (party, saved in NVS) gets its lights back; the idle pattern otherwise
        if (_toggleOnAct >= 0)
            resumeToggleLights();
        else
            applyIdlePattern();
    }

    // The action files: read again if none were found at setup (the file system mounts after the devices are set
    // up), a few times
    if (_actions.empty() && (_actionsRetries < 4) && (nowMs > 2000 + _actionsRetries * 3000))
    {
        _actionsRetries++;
        loadActions();
        buildTree();
        if (_idleShown && (_toggleOnAct >= 0))
            resumeToggleLights();
    }
    // The song folders are on the card, which mounts later still: all the actions are read again (the tree is
    // rebuilt from the saved selection) until every folder has been seen, a few times
    else if (!_foldersLoaded && !_songFolders.empty() && (_foldersRetries < 6) && (nowMs > 4000 + _foldersRetries * 4000) &&
             (_runAction < 0) && !_runningTemp)
    {
        _foldersRetries++;
        loadActions();
        buildTree();
        tellVoiceModes();
    }

    readButton(nowMs);
    checkWake(nowMs);

    // Power: low battery and critical run their actions once each per power cycle. Critical interrupts; the low
    // battery hint waits until nothing is running (no action, no voice request) so it is never lost
    if (Raft::isTimeout(nowMs, _lastPowerCheckMs, 500))
    {
        _lastPowerCheckMs = nowMs;
        bool valid = false;
        // Standby (the power device's): the LEDs go dark by themselves; awake again, the lights come back when nothing
        // is running (the press that woke it may have started an action, which shows its own)
        bool standby = (devValue(_powerDevice, "standby", valid) != 0) && valid;
        if (standby != _standby)
        {
            _standby = standby;
            LOG_I(MODULE_PREFIX, "%s", _standby ? "standby: lights off" : "awake");
            if (!_standby && (_runAction < 0) && !_runningTemp && !voiceBusy())
            {
                if (_toggleOnAct >= 0)
                    resumeToggleLights();
                else
                    applyIdlePattern();
            }
        }
        int state = (int)devValue(_powerDevice, "state", valid);
        if (valid && (state != _lastPowerState))
        {
            _lastPowerState = state;
            if ((state == 2) && !_batteryDone && (_batteryAct >= 0))
            {
                _batteryDone = true;
                _lowBattPending = false;
                startAction(_batteryAct);
            }
            else if ((state == 1) && !_lowBattDone && (_lowBattAct >= 0))
                _lowBattPending = true;
        }
        if (_lowBattPending && (_runAction < 0) && !_runningTemp && !voiceBusy())
        {
            _lowBattPending = false;
            _lowBattDone = true;
            startAction(_lowBattAct);
        }
    }

    // The clips the actions need: checked again when the synth's folder scan has found something
    if (_pSynth && (!_clipsChecked || (_clipsCheckedCount != _pSynth->clipNames().size())))
    {
        _clipsCheckedCount = _pSynth->clipNames().size();
        checkActionClips();
    }

    // Voice: the device is kept told of the sub-mode names (the tree is rebuilt after the action files load) and the
    // current one; when a request ends the words go back to the idle pattern
    tellVoiceModes();
    bool vBusy = voiceBusy();
    if (_voiceWasBusy && !vBusy && (_runAction < 0) && !_runningTemp)
        applyIdlePattern();
    _voiceWasBusy = vBusy;

    serviceSequencer(nowMs);

    // Status
    if (!Raft::isTimeout(nowMs, _lastStatusCheckMs, _pubMs))
        return;
    _lastStatusCheckMs = nowMs;
    std::vector<uint8_t> status;
    formStatus(status);
    if (status != _status)
    {
        _status.swap(status);
        _statusChangeMs = nowMs;
    }
}

/////////////////////////////////////////////////////////////////////////////////////////////////////////////////
/// @brief The button: edges of the light device's pressed bit, timed into gestures
void PanicButtonModes::readButton(uint32_t nowMs)
{
    bool valid = false;
    int pressedBits = (int)devValue(_lightDevice, "pressed", valid);
    if (!valid)
        return;
    bool raw = (pressedBits >> _pressBit) & 1;

    // A press held far too long is the plunger left down or a drifted baseline: ignored until it clears
    if (raw && _pressed && !_stuck && Raft::isTimeout(nowMs, _pressStartMs, _stuckMs))
    {
        _stuck = true;
        LOG_W(MODULE_PREFIX, "button held %ds: treating as stuck until released", (int)(_stuckMs / 1000));
    }
    if (raw != _pressed)
    {
        _pressed = raw;
        if (raw)
        {
            _pressStartMs = nowMs;
            _longFired = false;
            _setupFired = false;
            _presses++;
        }
        else
        {
            if (_stuck)
            {
                _stuck = false;
                _clickCount = 0;
                _pressFired = false;
            }
            else if (!_longFired)
            {
                if (nowMs - _pressStartMs <= _pressMaxMs)
                {
                    _clickCount++;
                    _lastReleaseMs = nowMs;
                    if (_clickCount >= 2)
                    {
                        // The first click may have acted already (instant press): give back what it took
                        _clickCount = 0;
                        if (_pressFired)
                            undoPress();
                        _pressFired = false;
                        onGesture(GESTURE_DOUBLE);
                    }
                    else if (instantPressOk())
                    {
                        // Act now; a second click within the window still makes it a double press
                        _pressFired = true;
                        onGesture(GESTURE_PRESS);
                    }
                }
                else
                {
                    // Too long for a click, too short for a long press: a press
                    _clickCount = 0;
                    _pressFired = false;
                    onGesture(GESTURE_PRESS);
                }
            }
        }
    }
    if (_pressed && !_stuck)
    {
        if (!_longFired && Raft::isTimeout(nowMs, _pressStartMs, _longMs))
        {
            _longFired = true;
            _clickCount = 0;
            _pressFired = false;
            onGesture(GESTURE_LONG);
        }
        if (_longFired && !_setupFired && Raft::isTimeout(nowMs, _pressStartMs, _setupMs))
        {
            _setupFired = true;
            onGesture(GESTURE_SETUP);
        }
    }
    // A single click once the double-press window has passed (unless it acted on release)
    if (!_pressed && (_clickCount == 1) && Raft::isTimeout(nowMs, _lastReleaseMs, _doubleMs))
    {
        _clickCount = 0;
        if (!_pressFired)
            onGesture(GESTURE_PRESS);
        _pressFired = false;
        _undoSub = -2;
    }
}

/// @brief Can a press act at release? In random, one-shot modes and dice, yes: a double press then just stops it.
///        Not in a toggle (it calls the house) or voice (it opens the mic), nor while a voice request runs
bool PanicButtonModes::instantPressOk() const
{
    if (!_instantPress || voiceBusy())
        return false;
    if ((_sel < 0) || ((uint32_t)_sel >= _subModes.size()))
        return true;
    // A press that would start a house scene waits out the double press (a double press to leave must not flick
    // the house lights)
    const SubMode& sm = _subModes[_sel];
    if (sm.sceneWanted() && !_sceneSub.equalsIgnoreCase(sm.name))
        return false;
    return (sm.kind == KIND_ONESHOT) || (sm.kind == KIND_DICE);
}

/// @brief An instant press became a double press: put the variant it took back, so the sub-mode's order (or its
///        bag) is as it was before the press
void PanicButtonModes::undoPress()
{
    if ((_undoSub == -2) || (_undoAct < 0))
        return;
    if (_undoSub == -1)
        _randomBag.push_back(_undoAct);
    else if ((uint32_t)_undoSub < _subModes.size())
    {
        SubMode& sm = _subModes[_undoSub];
        if (_undoCycle)
        {
            if (sm.cycleIdx > 0)
                sm.cycleIdx--;
        }
        else
            sm.bag.push_back(_undoAct);
    }
    _undoSub = -2;
    _undoAct = -1;
}

void PanicButtonModes::onGesture(Gesture gesture)
{
    _lastGesture = gesture;
    LOG_I(MODULE_PREFIX, "gesture %s in mode %s", gesture == GESTURE_PRESS ? "press" : gesture == GESTURE_DOUBLE ? "double" :
                gesture == GESTURE_LONG ? "long" : "setup", selName().c_str());
    switch (gesture)
    {
        case GESTURE_PRESS:
            onPress();
            break;
        case GESTURE_DOUBLE:
            if (voiceBusy() && _pVoice)
                _pVoice->sendCmdJSON(R"({"cancel":1})");
            nextMode(_announce);
            break;
        case GESTURE_LONG:
            if (voiceBusy() && _pVoice)
                _pVoice->sendCmdJSON(R"({"cancel":1})");
            stopAction(true);
            if (_toggleOnAct >= 0)
                toggleOff();
            sceneEnd();
            break;
        case GESTURE_SETUP:
            if (_setupAct >= 0)
                startAction(_setupAct);
            else
            {
                std::vector<String> steps = {
                    R"({"leds":{"pattern":"flash","colour":"ffffff","n":3,"onMs":200,"offMs":200}})",
                    R"({"wait":1300})"};
                startSteps(steps, false);
            }
            break;
        default:
            break;
    }
}

/// @brief The next mode: random, then each sub-mode in order, then random again (the double press, and "next mode"
///        by voice)
void PanicButtonModes::nextMode(bool announce)
{
    stopAction(false);
    int next = _sel + 1;
    if (next >= (int)_subModes.size())
        next = -1;
    setSel(next, announce);
}

/// @brief A press: what the selected mode says
void PanicButtonModes::onPress()
{
    if (voiceBusy())
    {
        if (_pVoice)
            _pVoice->sendCmdJSON(R"({"cancel":1})");
        return;
    }
    if ((_sel < 0) || ((uint32_t)_sel >= _subModes.size()))
        randomPress();
    else
        subModePress(_subModes[_sel]);
}

/// @brief Random: a shuffled bag of every enabled one-shot variant (weight = copies), each heard before any repeats
void PanicButtonModes::randomPress()
{
    _undoSub = -2;
    std::vector<int> pool;
    for (auto& sm : _subModes)
    {
        if ((sm.kind == KIND_TOGGLE) || (sm.kind == KIND_DICE) || !sm.inRandom)
            continue;
        for (int v : sm.variants)
        {
            if (!usable(v) || ((sm.kind == KIND_REQUEST) && !_actions[v].randomOk))
                continue;
            for (uint32_t w = 0; w < _actions[v].weight; w++)
                pool.push_back(v);
        }
    }
    int act = pickFromBag(_randomBag, pool);
    if (act < 0)
    {
        LOG_W(MODULE_PREFIX, "random: no variants available");
        return;
    }
    _undoSub = -1;
    _undoAct = act;
    _undoCycle = false;
    if (_actions[act].request)
        voiceAsk();
    else
        startAction(act);
}

/// @brief A press in a sub-mode: a one-shot variant (pinned, in order, or from the bag), the toggle, or a voice request
void PanicButtonModes::subModePress(SubMode& sm)
{
    _undoSub = -2;
    switch (sm.kind)
    {
        case KIND_REQUEST:
            voiceAsk();
            break;
        case KIND_DICE:
            rollDice();
            break;
        case KIND_TOGGLE:
        {
            if (_toggleOnAct >= 0)
            {
                toggleOff();
                break;
            }
            int act = sm.pinned.length() ? findAction(sm.pinned) : -1;
            if (!usable(act))
            {
                act = -1;
                for (int v : sm.variants)
                    if (usable(v)) { act = v; break; }
            }
            if (act < 0)
            {
                LOG_W(MODULE_PREFIX, "%s: no variant available", sm.name.c_str());
                break;
            }
            toggleOn(act);
            break;
        }
        default:
        {
            int act = sm.pinned.length() ? findAction(sm.pinned) : -1;
            if (!usable(act))
                act = -1;
            if (act < 0)
            {
                std::vector<int> pool;
                for (int v : sm.variants)
                    if (usable(v))
                        pool.push_back(v);
                if (pool.empty())
                {
                    LOG_W(MODULE_PREFIX, "%s: no variant available", sm.name.c_str());
                    break;
                }
                if (sm.cycle)
                {
                    act = pool[sm.cycleIdx % pool.size()];
                    sm.cycleIdx++;
                }
                else
                    act = pickFromBag(sm.bag, pool);
                _undoSub = &sm - _subModes.data();
                _undoAct = act;
                _undoCycle = sm.cycle;
            }
            sceneStart(sm.name);
            startAction(act);
            break;
        }
    }
}

/// @brief The next variant from a bag refilled from the pool (shuffled) when empty; never the last one run twice running
int PanicButtonModes::pickFromBag(std::vector<int>& bag, const std::vector<int>& pool)
{
    if (pool.empty())
        return -1;
    // Entries no longer in the pool (disabled or unavailable since) are dropped
    bag.erase(std::remove_if(bag.begin(), bag.end(), [&](int v) { return std::find(pool.begin(), pool.end(), v) == pool.end(); }), bag.end());
    if (bag.empty())
    {
        bag = pool;
        for (uint32_t i = bag.size() - 1; i > 0; i--)
            std::swap(bag[i], bag[esp_random() % (i + 1)]);
        // The new round should not start with what the last one ended with
        if ((bag.size() > 1) && (bag.back() == _lastRun))
            for (uint32_t i = 0; i < bag.size() - 1; i++)
                if (bag[i] != _lastRun) { std::swap(bag[i], bag.back()); break; }
    }
    int act = bag.back();
    bag.pop_back();
    return act;
}

void PanicButtonModes::voiceAsk()
{
    stopAction(false);
    if (_pVoice)
        _pVoice->sendCmdJSON(R"({"ask":1})");   // offline, the voice device says it can't reach the house
    else
        runOffline();
}

/// @brief The wake word (the mic's detector, plan 6.6): in the voice sub-mode, or always when configured so, it
///        starts a voice request as a press would, with the ding in place of the spoken prompt
void PanicButtonModes::checkWake(uint32_t nowMs)
{
    if (!Raft::isTimeout(nowMs, _lastWakeCheckMs, 100))
        return;
    _lastWakeCheckMs = nowMs;
    bool valid = false;
    double count = devValue(_micDevice, "wake", valid);
    if (!valid)
        return;
    if (!_wakeSeen)
    {
        _wakeSeen = true;
        _lastWakeCount = count;
        return;
    }
    if (count == _lastWakeCount)
        return;
    _lastWakeCount = count;
    bool voiceSel = (_sel >= 0) && ((uint32_t)_sel < _subModes.size()) && (_subModes[_sel].kind == KIND_REQUEST);
    if (!voiceSel && !_wakeAlways)
    {
        LOG_I(MODULE_PREFIX, "wake word heard, not in the voice sub-mode: ignored");
        return;
    }
    if (voiceBusy() || !_pVoice)
        return;
    LOG_I(MODULE_PREFIX, "wake word: voice request");
    stopAction(false);
    _pVoice->sendCmdJSON(R"({"ask":1,"wake":1})");
}

/////////////////////////////////////////////////////////////////////////////////////////////////////////////////
/// @brief Dice: the roll (the diceroll clip, else a chip-tune rattle) while the words flicker, then each die in
///        turn - the words flash its number while it is spoken ("three ... and five"); without the number clips
///        each die is counted out on the bell instead
void PanicButtonModes::rollDice()
{
    findDevices();
    _diceLast.clear();
    for (uint32_t i = 0; i < _diceCount; i++)
        _diceLast.push_back(1 + (esp_random() % 6));
    bool spoken = true;
    for (auto pWord : NUMBER_CLIPS)
        spoken = spoken && clipKnown(pWord);
    bool andClip = spoken && clipKnown("and");

    std::vector<String> steps;
    steps.push_back(R"({"leds":{"pattern":"beat","colour":"ffffff","rateMs":100,"onMs":40}})");
    if (clipKnown(ROLL_CLIP))
    {
        steps.push_back(String(R"({"play":")") + ROLL_CLIP + "\"}");
    }
    else
    {
        // The rattle: quick random notes slowing down as the dice tumble to a stop
        String notes = "[";
        uint32_t ms = 50;
        for (int i = 0; i < 18; i++)
        {
            notes += String(i ? "," : "") + "[" + String(64 + (esp_random() % 20)) + "," + String(ms) + "]";
            if (i >= 9)
                ms += 30;
        }
        notes += "]";
        steps.push_back(R"({"synth":{"instrument":"chip","velocity":100,"notes":)" + notes + "}}");
    }
    steps.push_back(R"({"wait":300})");
    String said;
    for (uint32_t i = 0; i < _diceLast.size(); i++)
    {
        uint32_t n = _diceLast[i];
        said += String(i ? " " : "") + String(n);
        if (i > 0)
        {
            if (andClip && (i == _diceLast.size() - 1))
                steps.push_back(R"({"play":"and"})");
            else
                steps.push_back(R"({"wait":350})");
        }
        steps.push_back(R"({"leds":{"pattern":"flash","colour":"ffffff","n":)" + String(n) + R"(,"onMs":130,"offMs":130}})");
        if (spoken)
        {
            steps.push_back(String(R"({"play":")") + NUMBER_CLIPS[n - 1] + "\"}");
            // The flashes (260 ms each) may outlast a short word (about 600 ms)
            steps.push_back(R"({"wait":)" + String(std::max<int>(100, (int)(n * 260) - 500)) + "}");
        }
        else
        {
            String bell = "[";
            for (uint32_t k = 0; k < n; k++)
                bell += String(k ? "," : "") + "[84,130],[0,130]";
            bell += "]";
            steps.push_back(R"({"synth":{"instrument":"bell","velocity":100,"notes":)" + bell + "}}");
        }
    }
    steps.push_back(R"({"wait":500})");
    LOG_I(MODULE_PREFIX, "dice: %s%s", said.c_str(), spoken ? "" : " (no number clips: counted on the bell)");
    stopAction(false);
    startSteps(steps, false);
    _tempName = DICE_SUBMODE;
}

bool PanicButtonModes::clipKnown(const char* pName) const
{
    if (!_pSynth)
        return false;
    for (auto& c : _pSynth->clipNames())
        if (c.equalsIgnoreCase(pName))
            return true;
    return false;
}

String PanicButtonModes::diceJson() const
{
    String json = "\"dice\":{\"n\":" + String(_diceCount) + ",\"last\":[";
    for (uint32_t i = 0; i < _diceLast.size(); i++)
        json += String(i ? "," : "") + String(_diceLast[i]);
    return json + "]}";
}

/// @brief A toggle variant on: its "on" steps (lights and sound kept as they leave them)
void PanicButtonModes::toggleOn(int action)
{
    if (!usable(action) || !_actions[action].toggle)
        return;
    // A variant that calls the house needs the house
    if (strstr(_actions[action].pJson, "\"home\"") && !homeOnline())
    {
        runOffline();
        return;
    }
    _toggleOnAct = action;
    saveState();
    startActionSteps(action, "on", true);
}

/// @brief The toggle variant that is on goes off: its "off" steps (if any), else just silence and the idle lights
void PanicButtonModes::toggleOff()
{
    int act = _toggleOnAct;
    _toggleOnAct = -1;
    saveState();
    if ((act < 0) || ((uint32_t)act >= _actions.size()))
        return;
    int offLen = 0;
    if ((RaftJson(_actions[act].pJson, false).getType("off", offLen) == RaftJsonIF::RAFT_JSON_ARRAY) && (offLen > 0))
        startActionSteps(act, "off", false);
    else
        stopAction(true);
}

/////////////////////////////////////////////////////////////////////////////////////////////////////////////////
/// @brief Selector: set, announce, save. The announcement is the mode's name spoken (the clip mode_<name>) with a
///        flash of the words; for a mode without its clip, a jingle and the words flashing, once for random and then
///        once more per sub-mode along the order
void PanicButtonModes::setSel(int sel, bool announce)
{
    if ((sel < -1) || (sel >= (int)_subModes.size()))
        return;
    bool changed = (sel != _sel);
    _sel = sel;
    // Leaving the sub-mode whose scene is on puts the house back
    if (_sceneSub.length() && !_sceneSub.equalsIgnoreCase(selName()))
        sceneEnd();
    saveState();
    LOG_I(MODULE_PREFIX, "mode %s", selName().c_str());
    tellVoiceModes();
    String nameClip = "mode_" + selName();
    if (announce && clipKnown(nameClip.c_str()))
    {
        std::vector<String> steps = {
            R"({"leds":{"pattern":"flash","colour":"ffffff","n":1,"onMs":500,"offMs":100}})",
            R"({"play":")" + nameClip + "\"}",
            R"({"wait":150})"};
        startSteps(steps, false);
    }
    else if (announce)
    {
        static const int JINGLE[] = {72, 76, 79, 84, 88, 91, 96, 100};
        uint32_t k = std::min<uint32_t>((uint32_t)(_sel + 2), sizeof(JINGLE) / sizeof(JINGLE[0]));
        String notes = "[";
        for (uint32_t i = 0; i < k; i++)
            notes += String(i ? "," : "") + "[" + String(JINGLE[i]) + ",180]";
        notes += "]";
        std::vector<String> steps = {
            String(R"({"leds":{"pattern":"flash","colour":"ffffff","n":)") + String(k) + R"(,"onMs":180,"offMs":180}})",
            R"({"synth":{"instrument":"bell","velocity":90,"notes":)" + notes + "}}",
            R"({"wait":)" + String(k * 360 + 100) + "}"};
        startSteps(steps, false);
    }
    else if (changed || ((_runAction < 0) && !_runningTemp))
    {
        applyIdlePattern();
    }
}

/// @brief The words while nothing runs: a white breathe, slower the calmer the mode (a toggle that is on keeps
///        its own lights). White only: the LEDs are seen through the printed words and colours do not come through
void PanicButtonModes::applyIdlePattern()
{
    if ((_toggleOnAct >= 0) || _standby)
        return;
    String name = selName();
    uint32_t rateMs = name == "random" ? 3000 : name == "panic" ? 1600 : name == "party" ? 1300 : name == "cars" ? 1100 :
                      name == "voice" ? 3600 : name == "dice" ? 2000 : 2400;
    ledsCmd(R"("seg":")" + _ledsSeg + R"(","pattern":"Breathe","params":{"rgb":"#ffffff","rateMs":)" + String(rateMs) + "}");
}

/// @brief A sub-mode's house scene on (its "on" script), if it has one, it is switched on and it isn't on already.
///        The script runs alongside the variant (a song starts at once); with the house offline the song still plays
void PanicButtonModes::sceneStart(const String& submode)
{
    int smIdx = findSubMode(submode);
    if ((smIdx < 0) || _sceneSub.equalsIgnoreCase(submode))
        return;
    const SubMode& sm = _subModes[smIdx];
    if (!sm.sceneWanted())
        return;
    if (_sceneSub.length())
        sceneEnd();
    HomeLink* pHome = HomeLink::instance();
    if (!pHome || !pHome->homeReady())
    {
        LOG_W(MODULE_PREFIX, "%s scene: the house is offline", sm.name.c_str());
        return;
    }
    // In order (one request at a time): the script, the HA scene, then the light, so a scene that sets the same
    // light doesn't undo it
    auto logResult = [](const String& what) {
        return [what](const HomeLink::Response& resp) {
            LOG_I(MODULE_PREFIX, "scene %s %s", what.c_str(), resp.ok ? "ok" : "failed");
        };
    };
    String done;
    if (sm.sceneEn && sm.sceneOn.length() && pHome->callScript(sm.sceneOn, "{}", logResult(sm.sceneOn)))
        done += sm.sceneOn;
    if (sm.haSceneEn && sm.haScene.length() && pHome->callService("scene", "turn_on", sm.haScene, logResult(sm.haScene)))
        done += (done.length() ? " " : "") + sm.haScene;
    if (sm.lightEn && sm.light.length() && pHome->callService("homeassistant", "turn_on", sm.light, logResult(sm.light + " on")))
        done += (done.length() ? " " : "") + sm.light;
    if (done.length() == 0)
        return;
    _sceneSub = sm.name;
    saveState();
    LOG_I(MODULE_PREFIX, "%s scene on (%s)", sm.name.c_str(), done.c_str());
}

/// @brief The scene that is on goes off (its "off" script)
void PanicButtonModes::sceneEnd()
{
    if (_sceneSub.length() == 0)
        return;
    int smIdx = findSubMode(_sceneSub);
    String script = ((smIdx >= 0) && _subModes[smIdx].sceneEn) ? _subModes[smIdx].sceneOff : String("");
    String light = ((smIdx >= 0) && _subModes[smIdx].lightEn) ? _subModes[smIdx].light : String("");
    LOG_I(MODULE_PREFIX, "%s scene off (%s%s%s)", _sceneSub.c_str(), script.length() ? script.c_str() : "no script",
                light.length() ? ", " : "", light.c_str());
    _sceneSub = "";
    saveState();
    HomeLink* pHome = HomeLink::instance();
    if (!pHome || !pHome->homeReady())
        return;
    if (script.length())
        pHome->callScript(script, "{}", [script](const HomeLink::Response& resp) {
            LOG_I(MODULE_PREFIX, "scene %s %s", script.c_str(), resp.ok ? "ok" : "failed");
        });
    if (light.length())
        pHome->callService("homeassistant", "turn_off", light, [light](const HomeLink::Response& resp) {
            LOG_I(MODULE_PREFIX, "scene %s off %s", light.c_str(), resp.ok ? "ok" : "failed");
        });
}

/// @brief After a restart with a toggle variant still on (saved in NVS), its lights: the leds steps of its "on" list,
///        without its sound or its call to the house (the house kept its own state)
void PanicButtonModes::resumeToggleLights()
{
    if ((_toggleOnAct < 0) || ((uint32_t)_toggleOnAct >= _actions.size()))
        return;
    std::vector<String> steps;
    RaftJson(_actions[_toggleOnAct].pJson, false).getArrayElems("on", steps);
    for (auto& s : steps)
    {
        RaftJson step(s);
        if (step.contains("leds"))
            stepLeds(RaftJson(step.getString("leds", "{}")));
    }
    LOG_I(MODULE_PREFIX, "%s was on before the restart: its lights are back", _actions[_toggleOnAct].name.c_str());
}

/////////////////////////////////////////////////////////////////////////////////////////////////////////////////
/// @brief The sequencer
void PanicButtonModes::startAction(int action)
{
    if ((action < 0) || ((uint32_t)action >= _actions.size()))
        return;
    // A toggle variant run by name (the page's Try) toggles
    if (_actions[action].toggle)
    {
        if (_toggleOnAct == action)
            toggleOff();
        else
        {
            if (_toggleOnAct >= 0)
                toggleOff();
            toggleOn(action);
        }
        return;
    }
    if (_actions[action].request)
    {
        voiceAsk();
        return;
    }
    startActionSteps(action, "steps", _actions[action].keep);
}

void PanicButtonModes::startActionSteps(int action, const char* pStepsKey, bool keep)
{
    stopAction(false);
    _runAction = action;
    _actionsRun++;
    _lastRun = action;
    std::vector<String> steps;
    RaftJson(_actions[action].pJson, false).getArrayElems(pStepsKey, steps);
    LOG_I(MODULE_PREFIX, "action %s %s (%d steps)", _actions[action].name.c_str(), pStepsKey, (int)steps.size());
    startSteps(steps, keep);
}

void PanicButtonModes::startSteps(const std::vector<String>& steps, bool keep)
{
    if (_runAction < 0)
    {
        stopAction(false);
        _runningTemp = true;
    }
    _tempSteps = steps;
    _tempName = "";
    _runKeep = keep;
    _stepIdx = 0;
    _waitKind = WAIT_NONE;
    _abortToOffline = false;
    _notes.clear();
}

/// @brief Stop what is running (sound off; the words to the idle pattern if asked)
void PanicButtonModes::stopAction(bool restoreIdle)
{
    bool wasRunning = (_runAction >= 0) || _runningTemp;
    if (_homeReqId && HomeLink::instance())
        HomeLink::instance()->cancelRequest(_homeReqId);
    _homeReqId = 0;
    _runAction = -1;
    _runningTemp = false;
    _tempName = "";
    _waitKind = WAIT_NONE;
    _notes.clear();
    if (wasRunning || restoreIdle)
    {
        synthAction("allOff", "");
        if (_pSynth)
            _pSynth->stopClip();
    }
    if (restoreIdle)
    {
        ledsCmd(R"("seg":")" + _ledsSeg + R"(","off":1)");
        applyIdlePattern();
    }
}

void PanicButtonModes::runOffline()
{
    if (_offlineAct >= 0)
        startAction(_offlineAct);
    else
    {
        std::vector<String> steps = {
            R"({"leds":{"pattern":"flash","colour":"ffffff","n":2,"onMs":150,"offMs":150}})",
            R"({"synth":{"instrument":"brass","notes":[[40,400]]}})"};
        startSteps(steps, false);
    }
}

void PanicButtonModes::serviceSequencer(uint32_t nowMs)
{
    if ((_runAction < 0) && !_runningTemp)
        return;

    // A wait in progress?
    if (_waitKind != WAIT_NONE)
    {
        bool done = false;
        bool timedOut = _stepTimeoutMs && Raft::isTimeout(nowMs, _stepStartMs, _stepTimeoutMs);
        switch (_waitKind)
        {
            case WAIT_TIME: done = (int32_t)(nowMs - _waitUntilMs) >= 0; break;
            case WAIT_CLIP: done = !_pSynth || !_pSynth->isClipPlaying() || timedOut; break;
            case WAIT_VOICE: done = !voiceBusy() || timedOut; break;
            case WAIT_NOTES: serviceNotes(nowMs); done = _notes.empty(); break;
            case WAIT_HOME:
                done = _homeDone || timedOut;
                if (done && (!_homeDone || !_homeOk) && _homeRequired)
                {
                    LOG_W(MODULE_PREFIX, "home step failed%s - stopping the action", timedOut ? " (timeout)" : "");
                    _homeReqId = 0;
                    _abortToOffline = true;
                    endAction();
                    return;
                }
                if (done)
                    _homeReqId = 0;
                break;
            default: done = true; break;
        }
        if (!done)
            return;
        _waitKind = WAIT_NONE;
        if (_stepIdx >= _tempSteps.size())
        {
            // The end-of-action wait (a clip finishing)
            endAction();
            return;
        }
        _stepIdx++;
    }

    // Next steps, until one waits
    for (int guard = 0; guard < 20; guard++)
    {
        if (_stepIdx >= _tempSteps.size())
        {
            endAction();
            return;
        }
        if (beginStep(_tempSteps[_stepIdx], nowMs))
            return;
        _stepIdx++;
    }
}

/// @brief Start a step; true if it set a wait
bool PanicButtonModes::beginStep(const String& stepJson, uint32_t nowMs)
{
    RaftJson step(stepJson);
    _stepStartMs = nowMs;
    _stepTimeoutMs = 0;

    if (step.contains("wait"))
    {
        _waitUntilMs = nowMs + step.getLong("wait", 0);
        _waitKind = WAIT_TIME;
        return true;
    }
    if (step.contains("play"))
    {
        // A clip by name or path; optional start, end and fade in seconds play a part of it
        String clip = step.getString("play", "");
        uint32_t startMs = (uint32_t)(step.getDouble("start", 0) * 1000);
        uint32_t endMs = (uint32_t)(step.getDouble("end", 0) * 1000);
        uint32_t fadeMs = (uint32_t)(step.getDouble("fade", PanicButtonSynth::DEFAULT_CLIP_FADE_MS / 1000.0) * 1000);
        if (!_pSynth || !_pSynth->playClip(clip, startMs, endMs, fadeMs))
            return false;
        if (step.getBool("bg", false))
            return false;
        _waitKind = WAIT_CLIP;
        // A minute is plenty for a clip; a whole song says how long to allow ("timeoutS")
        _stepTimeoutMs = (uint32_t)step.getLong("timeoutS", 60) * 1000;
        return true;
    }
    if (step.contains("leds"))
    {
        RaftJson leds(step.getString("leds", "{}"));
        stepLeds(leds);
        return false;
    }
    if (step.contains("synth"))
    {
        RaftJson synth(step.getString("synth", "{}"));
        return stepSynth(synth, nowMs);
    }
    if (step.contains("home"))
    {
        RaftJson home(step.getString("home", "{}"));
        String script = home.getString("script", "");
        _homeRequired = home.getBool("required", true);
        uint32_t timeoutMs = home.getLong("timeoutMs", 8000);
        HomeLink* pHome = HomeLink::instance();
        if (!pHome || !pHome->homeReady() || (script.length() == 0))
        {
            LOG_W(MODULE_PREFIX, "home step: %s", !pHome ? "no HomeLink" : !script.length() ? "no script" : "offline");
            if (_homeRequired)
            {
                _abortToOffline = true;
                _stepIdx = _tempSteps.size();     // nothing more runs
                return false;
            }
            return false;
        }
        _homeDone = false;
        _homeOk = false;
        _homeReqId = pHome->callScript(script, home.getString("data", "{}"), [this](const HomeLink::Response& resp) {
            _homeOk = resp.ok;
            _homeDone = true;
        });
        if (_homeReqId == 0)
        {
            if (_homeRequired)
            {
                _abortToOffline = true;
                _stepIdx = _tempSteps.size();
            }
            return false;
        }
        _waitKind = WAIT_HOME;
        _stepTimeoutMs = timeoutMs;
        return true;
    }
    if (step.contains("say"))
    {
        findDevices();
        if (!_pVoice)
            return false;
        String text = step.getString("say", "");
        String cmd = String(R"({"say":")") + Raft::escapeString(text.c_str(), true) + "\"}";
        if (_pVoice->sendCmdJSON(cmd.c_str()) != RAFT_OK)
            return false;
        _waitKind = WAIT_VOICE;
        _stepTimeoutMs = 30000;
        return true;
    }
    if (step.contains("script"))
    {
        String file = step.getString("script", "");
        SysManagerIF* pSysMan = _pDeviceManager ? _pDeviceManager->getSysManager() : nullptr;
        RestAPIEndpointManager* pEndpoints = pSysMan ? pSysMan->getRestAPIEndpointManager() : nullptr;
        if (pEndpoints && file.length())
        {
            String resp;
            pEndpoints->handleApiRequest(("upy/run/" + file).c_str(), resp, APISourceInfo(0));
            LOG_I(MODULE_PREFIX, "script %s: %s", file.c_str(), resp.c_str());
        }
        return false;
    }
    if (step.contains("stopAll"))
    {
        synthAction("allOff", "");
        if (_pSynth)
            _pSynth->stopClip();
        ledsCmd(R"("seg":")" + _ledsSeg + R"(","off":1)");
        return false;
    }
    LOG_W(MODULE_PREFIX, "unknown step %s", stepJson.substring(0, 60).c_str());
    return false;
}

/// @brief leds step: {"seg":"words","pattern":"alternate","colour":"ff0000","onMs":250,...} or {"rgb":"..."} or {"off":1}
bool PanicButtonModes::stepLeds(const RaftJsonIF& leds)
{
    String seg = leds.getString("seg", _ledsSeg.c_str());
    if (leds.getBool("off", false))
    {
        ledsCmd(R"("seg":")" + seg + R"(","off":1)");
        return false;
    }
    // Colour: "rrggbb" or [r, g, b]
    String colour;
    std::vector<int> rgb;
    if (leds.getArrayInts("colour", rgb) && (rgb.size() == 3))
    {
        char buf[8];
        snprintf(buf, sizeof(buf), "%02x%02x%02x", std::clamp(rgb[0], 0, 255), std::clamp(rgb[1], 0, 255), std::clamp(rgb[2], 0, 255));
        colour = buf;
    }
    else
    {
        colour = leds.getString("colour", "");
        if (colour.startsWith("#"))
            colour = colour.substring(1);
    }
    if (leds.contains("rgb"))
    {
        String rgbStr = leds.getString("rgb", "");
        if (rgbStr.startsWith("#"))
            rgbStr = rgbStr.substring(1);
        ledsCmd(R"("seg":")" + seg + R"(","rgb":")" + rgbStr + "\"");
        return false;
    }
    String pattern = leds.getString("pattern", "");
    if (pattern.length() == 0)
    {
        if (colour.length())
            ledsCmd(R"("seg":")" + seg + R"(","rgb":")" + colour + "\"");
        return false;
    }
    // Registered pattern names are capitalised
    pattern.setCharAt(0, toupper(pattern[0]));
    // Params: the colour (c for most patterns, rgb for Breathe) and every other key as given
    String params = "{";
    bool first = true;
    if (colour.length())
    {
        params += R"("c":")" + colour + R"(","rgb":"#)" + colour + "\"";
        first = false;
    }
    std::vector<String> keys;
    leds.getKeys("", keys);
    for (auto& key : keys)
    {
        if ((key == "seg") || (key == "pattern") || (key == "colour") || (key == "rgb") || (key == "off"))
            continue;
        int arrayLen = 0;
        bool isString = leds.getType(key.c_str(), arrayLen) == RaftJsonIF::RAFT_JSON_STRING;
        String val = leds.getString(key.c_str(), "");
        params += String(first ? "" : ",") + "\"" + key + "\":";
        params += isString ? ("\"" + val + "\"") : val;
        first = false;
    }
    params += "}";
    ledsCmd(R"("seg":")" + seg + R"(","pattern":")" + pattern + R"(","params":)" + params);
    return false;
}

/// @brief synth step: {"instrument":"brass","velocity":100,"glideMs":200,"bend":0,"notes":[[60,200],[64,200,1],[0,100]],
///        "repeat":2,"chord":[48,60,64],"ms":1000}; notes and chords wait for their time
bool PanicButtonModes::stepSynth(const RaftJsonIF& synth, uint32_t nowMs)
{
    if (synth.contains("instrument"))
        synthAction("instrument", synth.getString("instrument", "piano"));
    if (synth.contains("velocity"))
        synthAction("velocity", String(synth.getLong("velocity", 100)));
    if (synth.contains("glideMs"))
        synthAction("glideMs", String(synth.getLong("glideMs", 150)));
    if (synth.contains("bend"))
        synthAction("bend", String(synth.getLong("bend", 0)));
    if (synth.contains("vibrato"))
        synthAction("vibrato", String(synth.getLong("vibrato", 0)));
    if (synth.getBool("allOff", false))
        synthAction("allOff", "");

    _notes.clear();
    _noteIdx = 0;
    _noteSounding = false;
    _noteRepeat = std::max<long>(1, synth.getLong("repeat", 1));
    std::vector<int> chord;
    if (synth.getArrayInts("chord", chord) && !chord.empty())
    {
        for (int n : chord)
            synthAction("noteOn", String(std::clamp(n, 0, 127)));
        uint32_t ms = std::max<long>(10, synth.getLong("ms", 1000));
        _notes.push_back({0, (uint16_t)std::min<uint32_t>(ms, 65535), false});
        _noteCurrent = 0;
        _noteEndMs = nowMs + ms;
        _noteSounding = true;           // released by allOff when the rest ends
        _waitKind = WAIT_NOTES;
        return true;
    }
    std::vector<String> noteElems;
    if (synth.getArrayElems("notes", noteElems))
    {
        for (auto& e : noteElems)
        {
            // "[60,200]" or "[64,200,1]" (the 1: glide to it from the previous note)
            String s = e;
            s.replace("[", "");
            s.replace("]", "");
            int vals[3] = {0, 200, 0};
            int idx = 0, start = 0;
            while ((idx < 3) && (start <= (int)s.length()))
            {
                int comma = s.indexOf(',', start);
                String part = (comma < 0) ? s.substring(start) : s.substring(start, comma);
                part.trim();
                if (part.length())
                    vals[idx] = part.toInt();
                idx++;
                if (comma < 0)
                    break;
                start = comma + 1;
            }
            _notes.push_back({(uint8_t)std::clamp(vals[0], 0, 127), (uint16_t)std::clamp(vals[1], 1, 65535), vals[2] != 0});
            if (_notes.size() >= 128)
                break;
        }
    }
    if (_notes.empty())
        return false;
    // Start the first note now
    _noteIdx = 0;
    const Note& n = _notes[0];
    if (n.note)
        synthAction("noteOn", String(n.note));
    _noteCurrent = n.note;
    _noteSounding = n.note != 0;
    _noteEndMs = nowMs + n.ms;
    _waitKind = WAIT_NOTES;
    return true;
}

/// @brief Note sequences: the next note when the current one's time is up (legato into a glide)
void PanicButtonModes::serviceNotes(uint32_t nowMs)
{
    if (_notes.empty() || ((int32_t)(nowMs - _noteEndMs) < 0))
        return;
    uint32_t nextIdx = _noteIdx + 1;
    bool wrap = nextIdx >= _notes.size();
    if (wrap)
    {
        if (_noteRepeat > 1)
        {
            _noteRepeat--;
            nextIdx = 0;
        }
        else
        {
            // Done
            if (_noteSounding)
                synthAction("allOff", "");
            _noteSounding = false;
            _notes.clear();
            return;
        }
    }
    const Note& next = _notes[nextIdx];
    bool legato = next.glide && (next.note != 0) && _noteSounding;
    if (_noteSounding && !legato)
    {
        if (_noteCurrent)
            synthAction("noteOff", String(_noteCurrent));
        else
            synthAction("allOff", "");
        _noteSounding = false;
    }
    if (next.note)
    {
        synthAction(legato ? "glide" : "noteOn", String(next.note));
        _noteSounding = true;
    }
    _noteCurrent = next.note;
    _noteIdx = nextIdx;
    _noteEndMs = nowMs + next.ms;
}

/// @brief The action's steps are done: let a background clip finish, then silence and the idle lights
void PanicButtonModes::endAction()
{
    if (_waitKind != WAIT_HOME && !_abortToOffline && !_runKeep && _pSynth && _pSynth->isClipPlaying() && (_waitKind != WAIT_CLIP))
    {
        _waitKind = WAIT_CLIP;
        _stepStartMs = millis();
        _stepTimeoutMs = 60000;
        _stepIdx = _tempSteps.size();
        return;
    }
    bool keep = _runKeep && !_abortToOffline;
    bool offline = _abortToOffline;
    _runAction = -1;
    _runningTemp = false;
    _tempName = "";
    _waitKind = WAIT_NONE;
    _homeReqId = 0;
    if (!keep)
    {
        synthAction("allOff", "");
        ledsCmd(R"("seg":")" + _ledsSeg + R"(","off":1)");
        applyIdlePattern();
    }
    if (offline)
    {
        _abortToOffline = false;
        if (_toggleOnAct >= 0)
        {
            _toggleOnAct = -1;
            saveState();
        }
        runOffline();
    }
}

/////////////////////////////////////////////////////////////////////////////////////////////////////////////////
/// @brief Commands
RaftRetCode PanicButtonModes::sendCmdBinary(uint32_t formatCode, const uint8_t* pData, uint32_t dataLen)
{
    if (!pData || (dataLen == 0))
        return RAFT_INVALID_DATA;
    switch (pData[0])
    {
        case CMD_MODE:
            if ((dataLen < 2) || (pData[1] > _subModes.size())) return RAFT_INVALID_DATA;
            stopAction(false);
            setSel((int)pData[1] - 1, _announce);
            break;
        case CMD_NEXT_MODE:
            onGesture(GESTURE_DOUBLE);
            break;
        case CMD_PRESS:
            onGesture(GESTURE_PRESS);
            break;
        case CMD_RUN:
            if ((dataLen < 2) || (pData[1] == 0) || (pData[1] > _actions.size())) return RAFT_INVALID_DATA;
            startAction(pData[1] - 1);
            break;
        case CMD_STOP:
            if (voiceBusy() && _pVoice)
                _pVoice->sendCmdJSON(R"({"cancel":1})");
            stopAction(true);
            sceneEnd();
            break;
        case CMD_GESTURE:
            if ((dataLen < 2) || (pData[1] < 1) || (pData[1] > 4)) return RAFT_INVALID_DATA;
            onGesture((Gesture)pData[1]);
            break;
        default:
            return RAFT_INVALID_OPERATION;
    }
    return RAFT_OK;
}

/// @brief JSON command: {"run":"<action>"}, {"mode":"random"|"<submode>"}, {"stop":1}, {"press":1}, {"steps":[...]} (run steps),
///        {"roll":1} (roll the dice), {"dice":<1..6>} (how many)
RaftRetCode PanicButtonModes::sendCmdJSON(const char* jsonCmd)
{
    if (!jsonCmd)
        return RAFT_INVALID_DATA;
    RaftJson cmd(jsonCmd, false);
    if (cmd.contains("voice"))
        return voiceIntent(RaftJson(cmd.getString("voice", "{}"))) ? RAFT_OK : RAFT_INVALID_DATA;
    String run = cmd.getString("run", "");
    if (run.length())
    {
        int idx = findAction(run);
        if (idx < 0)
            return RAFT_INVALID_DATA;
        startAction(idx);
        return RAFT_OK;
    }
    String mode = cmd.getString("mode", "");
    if (mode.length())
    {
        int sel = mode.equalsIgnoreCase("random") ? -1 : findSubMode(mode);
        if ((sel < 0) && !mode.equalsIgnoreCase("random"))
            return RAFT_INVALID_DATA;
        stopAction(false);
        setSel(sel, cmd.getBool("announce", _announce));
        return RAFT_OK;
    }
    if (cmd.getBool("stop", false))
    {
        stopAction(true);
        sceneEnd();
        return RAFT_OK;
    }
    if (cmd.getBool("roll", false))
    {
        rollDice();
        return RAFT_OK;
    }
    if (cmd.contains("dice"))
    {
        _diceCount = std::clamp<long>(cmd.getLong("dice", _diceCount), 1, MAX_DICE);
        saveState();
        return RAFT_OK;
    }
    if (cmd.getBool("press", false))
    {
        onGesture(GESTURE_PRESS);
        return RAFT_OK;
    }
    std::vector<String> steps;
    if (cmd.getArrayElems("steps", steps) && !steps.empty())
    {
        stopAction(false);
        startSteps(steps, cmd.getBool("keep", false));
        return RAFT_OK;
    }
    return RAFT_INVALID_DATA;
}

/////////////////////////////////////////////////////////////////////////////////////////////////////////////////
/// @brief Named values: mode (0 random, then the sub-modes), busy, action, party (a toggle is on), presses, pressed
double PanicButtonModes::getNamedValue(const char* pParam, bool& isFresh) const
{
    isFresh = true;
    if (strcasecmp(pParam, "mode") == 0) return _sel + 1;
    if (strcasecmp(pParam, "busy") == 0) return ((_runAction >= 0) || _runningTemp) ? 1 : 0;
    if (strcasecmp(pParam, "action") == 0) return _runAction + 1;
    if (strcasecmp(pParam, "party") == 0) return ((_toggleOnAct >= 0) || _sceneSub.length()) ? 1 : 0;
    if (strcasecmp(pParam, "dice") == 0) return _diceCount;
    if (strcasecmp(pParam, "presses") == 0) return _presses;
    if (strcasecmp(pParam, "pressed") == 0) return _pressed ? 1 : 0;
    isFresh = false;
    return 0;
}

/////////////////////////////////////////////////////////////////////////////////////////////////////////////////
/// @brief Status: mode, action (1..N, 0 none), busy, party, gesture, pressed, presses (<H)
void PanicButtonModes::formStatus(std::vector<uint8_t>& status) const
{
    status.clear();
    status.reserve(STATUS_LEN);
    status.push_back((uint8_t)(_sel + 1));
    status.push_back((uint8_t)((_runAction >= 0) ? _runAction + 1 : 0));
    status.push_back(((_runAction >= 0) || _runningTemp) ? 1 : 0);
    status.push_back(((_toggleOnAct >= 0) || _sceneSub.length()) ? 1 : 0);
    status.push_back(_lastGesture);
    status.push_back(_pressed ? 1 : 0);
    uint16_t presses = (uint16_t)std::min<uint32_t>(_presses, 65535);
    status.push_back(presses & 0xff);
    status.push_back(presses >> 8);
}

String PanicButtonModes::getStatusJSON() const
{
    std::vector<uint8_t> data;
    uint16_t timeVal = (uint16_t)(_statusChangeMs & 0xFFFF);
    data.push_back(timeVal >> 8);
    data.push_back(timeVal & 0xff);
    data.insert(data.end(), _status.begin(), _status.end());
    return "{\"" + String(getDeviceID().getAddress()) + "\":{\"x\":\"" + Raft::getHexStr(data.data(), data.size()) +
            "\",\"_i\":\"" + String(getDeviceTypeIndex()) + "\"}}";
}

std::vector<uint8_t> PanicButtonModes::getStatusBinary() const
{
    std::vector<uint8_t> data;
    uint16_t timeVal = (uint16_t)(_statusChangeMs & 0xFFFF);
    data.push_back(timeVal >> 8);
    data.push_back(timeVal & 0xff);
    data.insert(data.end(), _status.begin(), _status.end());
    std::vector<uint8_t> binBuf;
    genBinaryDataMsg(binBuf, getDeviceTypeIndex(), DeviceOnlineState::ONLINE, 0, data);
    return binBuf;
}

String PanicButtonModes::getDebugJSON(bool includeBraces) const
{
    char buf[300];
    snprintf(buf, sizeof(buf), R"("mode":"%s","on":%d,"action":%d,"temp":%d,"step":%u,"wait":%d,"pressed":%d,"presses":%u,"gesture":%d,"actions":%d,"submodes":%d,"run":%u,"online":%d,"voice":%d)",
                selName().c_str(), _toggleOnAct, _runAction, _runningTemp, (unsigned)_stepIdx, _waitKind, _pressed, (unsigned)_presses,
                _lastGesture, (int)_actions.size(), (int)_subModes.size(), (unsigned)_actionsRun, homeOnline(), _pVoice != nullptr);
    return includeBraces ? "{" + String(buf) + "}" : String(buf);
}

uint32_t PanicButtonModes::getDeviceInfoTimestampMs(bool includeElemOnlineStatusChanges, bool includePollDataUpdates) const
{
    return _statusChangeMs;
}

/////////////////////////////////////////////////////////////////////////////////////////////////////////////////
/// @brief Device type record: the actions by name (run), the modes (mode)
bool PanicButtonModes::getDeviceTypeRecord(DeviceTypeRecordDynamic& devTypeRec) const
{
    String runMap = "{";
    for (uint32_t i = 0; i < _actions.size(); i++)
    {
        char entry[16];
        snprintf(entry, sizeof(entry), "\"%02x%02x\"", (unsigned)CMD_RUN, (unsigned)(i + 1));
        runMap += String(i ? ",\"" : "\"") + _actions[i].name + "\":" + entry;
    }
    runMap += "}";
    String modeMap = R"({"random":"0100")";
    String modeDesc = "0 random";
    for (uint32_t m = 0; m < _subModes.size(); m++)
    {
        char entry[16];
        snprintf(entry, sizeof(entry), "\"%02x%02x\"", (unsigned)CMD_MODE, (unsigned)(m + 1));
        modeMap += ",\"" + _subModes[m].name + "\":" + entry;
        modeDesc += ", " + String(m + 1) + " " + _subModes[m].name;
    }
    modeMap += "}";
    String json =
        String(R"~({"name":"PanicButton Modes","desc":"The panic button's modes and actions","manu":"Rob Dobson","type":"PanicButtonModes","clas":["CTRL"],)~"
        R"~("resp":{"b":)~") + String(STATUS_LEN) + R"~(,"a":[)~"
            R"~({"n":"mode","t":"B","r":[0,255],"f":"d","o":"uint8","desc":")~" + modeDesc + R"~("},)~"
            R"~({"n":"action","t":"B","r":[0,255],"f":"d","o":"uint8","desc":"Action running (number in the actions list, 0 none)"},)~"
            R"~({"n":"busy","t":"B","r":[0,1],"f":"b","o":"bool"},)~"
            R"~({"n":"party","t":"B","r":[0,1],"f":"b","o":"bool","desc":"A party is on (a house scene, or a toggle variant)"},)~"
            R"~({"n":"gesture","t":"B","r":[0,4],"f":"d","o":"uint8","desc":"Last gesture: 1 press, 2 double, 3 long, 4 very long"},)~"
            R"~({"n":"pressed","t":"B","r":[0,1],"f":"b","o":"bool","desc":"The button is down"},)~"
            R"~({"n":"presses","t":"<H","r":[0,65535],"f":"d","o":"uint16","vs":false})~"
        R"~(]},)~"
        R"~("actions":[)~"
            R"~({"n":"mode","map":)~" + modeMap + R"~(,"desc":"Set the mode"},)~"
            R"~({"n":"nextMode","w":"02","desc":"Next mode (as a double press)"},)~"
            R"~({"n":"press","w":"03","desc":"As if the button were pressed"},)~"
            R"~({"n":"run","t":"B","w":"04","r":[1,255],"desc":"Run an action by its number in modes/actions (by name: devman/cmdjson {\"device\":\"modes\",\"run\":\"<name>\"})"},)~"
            R"~({"n":"stop","w":"05","desc":"Stop what is running"},)~"
            R"~({"n":"gesture","t":"B","w":"06","r":[1,4],"desc":"Simulate a gesture: 1 press, 2 double, 3 long, 4 very long"})~"
        R"~(]})~";
    devTypeRec = DeviceTypeRecordDynamic(getConfiguredDeviceType().c_str(), "", "", "", "", STATUS_LEN, json.c_str(), nullptr);
    return true;
}

/////////////////////////////////////////////////////////////////////////////////////////////////////////////////
/// @brief REST for the web page: modes/status, modes/actions, modes/tree, modes/select
void PanicButtonModes::addRestAPIEndpoints(RestAPIEndpointManager& endpointManager)
{
    // One endpoint, "modes", with the sub-command as the second path element (endpoint names are single words)
    endpointManager.addEndpoint("modes", RestAPIEndpoint::ENDPOINT_CALLBACK, RestAPIEndpoint::ENDPOINT_GET,
                std::bind(&PanicButtonModes::apiModes, this, std::placeholders::_1, std::placeholders::_2, std::placeholders::_3),
                "The panic button: modes/status (its state in one JSON object for the web page), modes/actions (the actions), "
                "modes/tree (sub-modes and variants with the selection), modes/select?mode=|pin=<submode>:<variant>|en=<variant>&v=0/1|scene=<submode>&v=0/1|"
                "w=<variant>&v=1-20|cycle=<submode>&v=0/1|all=<submode>&v=0/1");
}

RaftRetCode PanicButtonModes::apiModes(const String& reqStr, String& respStr, const APISourceInfo& sourceInfo)
{
    String sub = RestAPIEndpointManager::getNthArgStr(reqStr.c_str(), 1);
    if (sub.equalsIgnoreCase("status")) return apiStatus(reqStr, respStr, sourceInfo);
    if (sub.equalsIgnoreCase("actions")) return apiActions(reqStr, respStr, sourceInfo);
    if (sub.equalsIgnoreCase("tree")) return apiTree(reqStr, respStr, sourceInfo);
    if (sub.equalsIgnoreCase("select")) return apiSelect(reqStr, respStr, sourceInfo);
    return Raft::setJsonErrorResult(reqStr.c_str(), respStr, "failUnknownAPI");
}

/// @brief One status object for the web page, from the devices' named values
RaftRetCode PanicButtonModes::apiStatus(const String& reqStr, String& respStr, const APISourceInfo& sourceInfo)
{
    findDevices();
    auto num = [this](const String& dev, const char* pParam) {
        bool valid = false;
        double v = devValue(dev, pParam, valid);
        return valid ? String(v, (strcmp(pParam, "battV") == 0) ? 3 : 0) : String("null");
    };
    auto numDp = [this](const String& dev, const char* pParam, int dp) {
        bool valid = false;
        double v = devValue(dev, pParam, valid);
        return valid ? String(v, dp) : String("null");
    };
    String json = "\"mode\":\"" + selName() + "\",\"party\":" + String(((_toggleOnAct >= 0) || _sceneSub.length()) ? 1 : 0) +
                ",\"on\":\"" + ((_toggleOnAct >= 0) ? _actions[_toggleOnAct].name : String("")) + "\"" +
                ",\"scene\":\"" + _sceneSub + "\"" +
                ",\"busy\":" + String(((_runAction >= 0) || _runningTemp) ? 1 : 0) +
                ",\"action\":\"" + ((_runAction >= 0) ? _actions[_runAction].name : _tempName) + "\"" +
                ",\"gesture\":" + String(_lastGesture) + ",\"pressed\":" + String(_pressed ? 1 : 0) + ",\"presses\":" + String(_presses) +
                ",\"actionsRun\":" + String(_actionsRun);
    json += ",\"button\":{\"ir\":" + num(_lightDevice, "ir2") + ",\"prox\":" + num(_lightDevice, "prox2") +
                ",\"pressedBits\":" + num(_lightDevice, "pressed") + ",\"amb\":" + num(_lightDevice, "amb0") + "}";
    json += ",\"power\":{\"usb\":" + num(_powerDevice, "usb") + ",\"charging\":" + num(_powerDevice, "charging") +
                ",\"battPct\":" + num(_powerDevice, "battPct") + ",\"battV\":" + num(_powerDevice, "battV") +
                ",\"state\":" + num(_powerDevice, "state") + ",\"idleOffS\":" + num(_powerDevice, "idleOffS") +
                ",\"rstReason\":" + num(_powerDevice, "rstReason") + ",\"relatches\":" + num(_powerDevice, "relatches") + "}";
    json += ",\"voice\":{\"present\":" + String(_pVoice ? 1 : 0) + ",\"busy\":" + num(_voiceDevice, "busy") +
                ",\"state\":" + num(_voiceDevice, "state") + ",\"result\":" + num(_voiceDevice, "result") +
                ",\"level\":" + num(_voiceDevice, "level") +
                ",\"heard\":\"" + Raft::escapeString(_voiceHeard.c_str(), true) + "\",\"intent\":\"" + Raft::escapeString(_voiceIntent.c_str(), true) + "\"}";
    json += "," + diceJson();
    json += ",\"volume\":{\"pct\":" + num(_synthDevice, "volume") + ",\"capPct\":" + num(_synthDevice, "volCapPct") + ",\"underruns\":" + num(_synthDevice, "underruns") + "}";
    // The microphone's published levels (it has no audio path out)
    json += ",\"mic\":{\"on\":" + num(_micDevice, "on") + ",\"spk\":" + num(_micDevice, "spk") +
                ",\"level\":" + num(_micDevice, "level") + ",\"peak\":" + num(_micDevice, "peak") +
                ",\"clip\":" + num(_micDevice, "clipCount") + ",\"loadPct\":" + num(_micDevice, "loadPct") +
                ",\"wake\":" + num(_micDevice, "wake") + ",\"wakeOn\":" + num(_micDevice, "wakeOn") + ",\"wakeWanted\":" + num(_micDevice, "wakeWanted") +
                ",\"wakeLoaded\":" + num(_micDevice, "wakeLoaded") + ",\"wakeScore\":" + numDp(_micDevice, "wakeScore", 3) +
                ",\"wakeSens\":" + num(_micDevice, "wakeSens") + ",\"wakeUs\":" + num(_micDevice, "wakeUs") + ",\"wakeMaxUs\":" + num(_micDevice, "wakeMaxUs") +
                ",\"wakeAlways\":" + String(_wakeAlways ? 1 : 0) + "}";
    HomeLink* pHome = HomeLink::instance();
    json += ",\"home\":{\"present\":" + String(pHome ? 1 : 0) + ",\"configured\":" + String((pHome && pHome->isConfigured()) ? 1 : 0) +
                ",\"online\":" + String((pHome && pHome->isOnline()) ? 1 : 0) +
                ",\"webhook\":" + String((pHome && pHome->webhookConfigured()) ? 1 : 0) +
                ",\"assist\":" + String((pHome && pHome->assistConfigured()) ? 1 : 0) +
                ",\"ready\":" + String((pHome && pHome->homeReady()) ? 1 : 0) + "}";
    json += ",\"clips\":[";
    if (_pSynth)
    {
        const std::vector<String>& clips = _pSynth->clipNames();
        for (uint32_t i = 0; i < clips.size(); i++)
            json += String(i ? ",\"" : "\"") + clips[i] + "\"";
    }
    json += "],\"clipPlaying\":" + String((_pSynth && _pSynth->isClipPlaying()) ? 1 : 0);
    return Raft::setJsonBoolResult(reqStr.c_str(), respStr, true, json.c_str());
}

/// @brief Every action (name, description, available, keep, submode) - the roles too
RaftRetCode PanicButtonModes::apiActions(const String& reqStr, String& respStr, const APISourceInfo& sourceInfo)
{
    String json = "\"mode\":\"" + selName() + "\",\"party\":" + String(((_toggleOnAct >= 0) || _sceneSub.length()) ? 1 : 0) + ",\"actions\":[";
    for (uint32_t i = 0; i < _actions.size(); i++)
    {
        json += String(i ? "," : "") + R"({"name":")" + _actions[i].name + R"(","desc":")" + Raft::escapeString(_actions[i].desc.c_str(), true) +
                    R"(","ok":)" + String(_actions[i].available ? 1 : 0) + ",\"keep\":" + String(_actions[i].keep ? 1 : 0) +
                    R"(,"submode":")" + _actions[i].submode + "\"}";
    }
    json += "]";
    return Raft::setJsonBoolResult(reqStr.c_str(), respStr, true, json.c_str());
}

/// @brief The tree: sub-modes in order with their variants, and the selection
String PanicButtonModes::treeJson() const
{
    String json = "\"mode\":\"" + selName() + "\",\"on\":\"" + ((_toggleOnAct >= 0) ? _actions[_toggleOnAct].name : String("")) + "\",\"submodes\":[";
    uint32_t randomCount = 0;
    for (uint32_t s = 0; s < _subModes.size(); s++)
    {
        const SubMode& sm = _subModes[s];
        json += String(s ? "," : "") + R"({"name":")" + sm.name + R"(","kind":")" + kindName(sm.kind) + R"(","cycle":)" + String(sm.cycle ? 1 : 0) +
                    R"(,"random":)" + String(sm.inRandom ? 1 : 0) + R"(,"pinned":")" + sm.pinned + "\"";
        if (sm.hasScene)
            json += R"(,"scene":{"on":")" + sm.sceneOn + R"(","off":")" + sm.sceneOff + R"(","en":)" + String(sm.sceneEn ? 1 : 0) +
                        R"(,"active":)" + String(_sceneSub.equalsIgnoreCase(sm.name) ? 1 : 0) +
                        R"(,"light":")" + sm.light + R"(","lightEn":)" + String(sm.lightEn ? 1 : 0) +
                        R"(,"haScene":")" + sm.haScene + R"(","haSceneEn":)" + String(sm.haSceneEn ? 1 : 0) + "}";
        json += R"(,"variants":[)";
        for (uint32_t i = 0; i < sm.variants.size(); i++)
        {
            const ActionDef& a = _actions[sm.variants[i]];
            json += String(i ? "," : "") + R"({"name":")" + a.name + R"(","title":")" + Raft::escapeString(a.title.c_str(), true) +
                        R"(","desc":")" + Raft::escapeString(a.desc.c_str(), true) + R"(","ok":)" + String(a.available ? 1 : 0) +
                        ",\"en\":" + String(a.enabled ? 1 : 0) + ",\"w\":" + String(a.weight) + "}";
            // What random draws from: each one-shot variant goes in as many times as its weight
            if (a.available && a.enabled && sm.inRandom && (sm.kind != KIND_TOGGLE) && (sm.kind != KIND_DICE) &&
                    ((sm.kind != KIND_REQUEST) || a.randomOk))
                randomCount += (sm.kind == KIND_ONESHOT) ? a.weight : 1;
        }
        json += "]}";
    }
    json += "],\"random\":{\"n\":" + String(randomCount) + "}," + diceJson();
    return json;
}

RaftRetCode PanicButtonModes::apiTree(const String& reqStr, String& respStr, const APISourceInfo& sourceInfo)
{
    return Raft::setJsonBoolResult(reqStr.c_str(), respStr, true, treeJson().c_str());
}

/// @brief Change the selection: mode=random|<submode>, pin=<submode>:<variant> ("<submode>:" unpins),
///        en=<variant>&v=0|1, w=<variant>&v=1..20, cycle=<submode>&v=0|1, all=<submode>&v=0|1 (every variant),
///        dice=<1..6> (how many dice), scene=<submode>&v=0|1 (run its house scene or not); the tree is returned
RaftRetCode PanicButtonModes::apiSelect(const String& reqStr, String& respStr, const APISourceInfo& sourceInfo)
{
    std::vector<String> params;
    std::vector<RaftJson::NameValuePair> nvs;
    RestAPIEndpointManager::getParamsAndNameValues(reqStr.c_str(), params, nvs);
    String v;
    for (auto& nv : nvs)
        if (nv.name.equalsIgnoreCase("v"))
            v = nv.value;
    bool changed = false;
    String err;
    for (auto& nv : nvs)
    {
        if (nv.name.equalsIgnoreCase("mode"))
        {
            int sel = nv.value.equalsIgnoreCase("random") ? -1 : findSubMode(nv.value);
            if ((sel < 0) && !nv.value.equalsIgnoreCase("random")) { err = "no such mode"; break; }
            stopAction(false);
            setSel(sel, false);
        }
        else if (nv.name.equalsIgnoreCase("pin"))
        {
            int colon = nv.value.indexOf(':');
            String smName = (colon >= 0) ? nv.value.substring(0, colon) : nv.value;
            String variant = (colon >= 0) ? nv.value.substring(colon + 1) : String("");
            int smIdx = findSubMode(smName);
            if (smIdx < 0) { err = "no such submode"; break; }
            int act = variant.length() ? findAction(variant) : -1;
            if (variant.length() && ((act < 0) || !_actions[act].submode.equalsIgnoreCase(smName))) { err = "no such variant"; break; }
            // Pinning a different toggle variant while one is on turns that one off first
            if ((_subModes[smIdx].kind == KIND_TOGGLE) && (_toggleOnAct >= 0) && (_toggleOnAct != act))
                toggleOff();
            _subModes[smIdx].pinned = variant.length() ? _actions[act].name : String("");
            changed = true;
        }
        else if (nv.name.equalsIgnoreCase("en") || nv.name.equalsIgnoreCase("w"))
        {
            int act = findAction(nv.value);
            if ((act < 0) || (_actions[act].submode.length() == 0)) { err = "no such variant"; break; }
            if (nv.name.equalsIgnoreCase("en"))
                _actions[act].enabled = (v != "0");
            else
                _actions[act].weight = std::clamp<long>(v.toInt(), 1, 20);
            changed = true;
        }
        else if (nv.name.equalsIgnoreCase("dice"))
        {
            _diceCount = std::clamp<long>(nv.value.toInt(), 1, MAX_DICE);
            changed = true;
        }
        else if (nv.name.equalsIgnoreCase("scene"))
        {
            // Run the sub-mode's house scene or not; switched off while on, the house goes back now
            int smIdx = findSubMode(nv.value);
            if ((smIdx < 0) || (_subModes[smIdx].sceneOn.length() == 0)) { err = "no scene for that submode"; break; }
            bool en = (v != "0");
            // Switched off while on: its "off" script runs now (sceneEnd only runs it while enabled)
            if (!en && _sceneSub.equalsIgnoreCase(_subModes[smIdx].name))
                sceneEnd();
            _subModes[smIdx].sceneEn = en;
            changed = true;
        }
        else if (nv.name.equalsIgnoreCase("light") || nv.name.equalsIgnoreCase("lightEn") ||
                 nv.name.equalsIgnoreCase("haScene") || nv.name.equalsIgnoreCase("haSceneEn"))
        {
            // The scene's light (light.x / switch.x) and HA scene (scene.x), and whether each is used
            int smIdx = findSubMode(nv.value);
            if ((smIdx < 0) || !_subModes[smIdx].hasScene) { err = "no scene for that submode"; break; }
            SubMode& sm = _subModes[smIdx];
            bool isLight = nv.name.equalsIgnoreCase("light"), isScene = nv.name.equalsIgnoreCase("haScene");
            if (isLight || isScene)
            {
                String ent = v;
                ent.trim();
                ent.toLowerCase();
                bool ok = true;
                for (uint32_t i = 0; i < ent.length(); i++)
                    if (!isalnum((unsigned char)ent[i]) && (ent[i] != '_') && (ent[i] != '.'))
                        ok = false;
                if (ent.length() && isLight && !ent.startsWith("light.") && !ent.startsWith("switch."))
                    ok = false;
                if (ent.length() && isScene && !ent.startsWith("scene."))
                    ok = false;
                if (!ok) { err = isLight ? "light must be light.<id> or switch.<id>" : "scene must be scene.<id>"; break; }
                // A light changed while the scene is on: the old one goes off now
                if (isLight && sm.lightEn && _sceneSub.equalsIgnoreCase(sm.name) && sm.light.length() && (sm.light != ent) &&
                        HomeLink::instance() && HomeLink::instance()->homeReady())
                    HomeLink::instance()->callService("homeassistant", "turn_off", sm.light, nullptr);
                (isLight ? sm.light : sm.haScene) = ent;
            }
            else if (nv.name.equalsIgnoreCase("lightEn"))
            {
                bool en = (v != "0");
                // Switched off while the scene is on: the light goes off now
                if (!en && sm.lightEn && _sceneSub.equalsIgnoreCase(sm.name) && sm.light.length() &&
                        HomeLink::instance() && HomeLink::instance()->homeReady())
                    HomeLink::instance()->callService("homeassistant", "turn_off", sm.light, nullptr);
                sm.lightEn = en;
            }
            else
                sm.haSceneEn = (v != "0");
            changed = true;
        }
        else if (nv.name.equalsIgnoreCase("cycle") || nv.name.equalsIgnoreCase("all"))
        {
            int smIdx = findSubMode(nv.value);
            if (smIdx < 0) { err = "no such submode"; break; }
            if (nv.name.equalsIgnoreCase("cycle"))
                _subModes[smIdx].cycle = (v != "0");
            else
                for (int a : _subModes[smIdx].variants)
                    _actions[a].enabled = (v != "0");
            changed = true;
        }
    }
    if (err.length())
        return Raft::setJsonErrorResult(reqStr.c_str(), respStr, err.c_str());
    if (changed)
        saveState();
    return Raft::setJsonBoolResult(reqStr.c_str(), respStr, true, treeJson().c_str());
}
