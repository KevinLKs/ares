//settings which need validating, or which need more than the stored value to change in order to take effect.
//any other existing setting may also be changed; those are assumed to be read when a game is loaded.
struct ControlSetting {
  enum class When : u32 { Now, NextLoad, NextStart };
  const char* path;
  char type;  //b = boolean, n = natural, r = real, s = string
  When when;
  const char* allowed = nullptr;  //choices separated by "|", or "minimum..maximum"
};

static const ControlSetting controlSettings[] = {
  #define Now      ControlSetting::When::Now
  #define NextLoad ControlSetting::When::NextLoad
  #define NextStart ControlSetting::When::NextStart
  {"Video/Driver", 's', Now},
  {"Video/Monitor", 's', Now},
  {"Video/Format", 's', Now},
  {"Video/Exclusive", 'b', Now},
  {"Video/Blocking", 'b', Now},
  {"Video/PresentSRGB", 'b', Now},
  {"Video/ThreadedRenderer", 'b', Now},
  {"Video/NativeFullScreen", 'b', Now},
  {"Video/Flush", 'b', Now},
  {"Video/Shader", 's', Now},
  {"Video/WindowWidth", 'n', NextStart},
  {"Video/WindowHeight", 'n', NextStart},
  {"Video/Output", 's', Now, "Scale|Integer|IntegerFixed|Stretch"},
  {"Video/FixedScale", 'n', Now, "1..16"},
  {"Video/AspectCorrectionMode", 's', Now, "None|Standard|Anamorphic"},
  {"Video/AdaptiveSizing", 'b', Now},
  {"Video/AutoCentering", 'b', Now},
  {"Video/Luminance", 'r', Now, "0..1"},
  {"Video/Saturation", 'r', Now, "0..2"},
  {"Video/Gamma", 'r', Now, "1..2"},
  {"Video/ColorBleed", 'b', Now},
  {"Video/ColorEmulation", 'b', Now},
  {"Video/InterframeBlending", 'b', Now},
  {"Video/Deinterlacing", 's', Now, "Weave|Bob|Blend|Phosphor"},
  {"Video/Overscan", 'b', Now},
  {"Video/PixelAccuracy", 'b', Now},

  {"Audio/Device", 's', Now},
  {"Audio/Frequency", 'n', Now},
  {"Audio/Latency", 'n', Now},
  {"Audio/Blocking", 'b', Now},
  {"Audio/Dynamic", 'b', Now},
  {"Audio/Mute", 'b', Now},
  {"Audio/Volume", 'r', Now, "0..2"},
  {"Audio/Balance", 'r', Now, "-1..1"},

  {"Input/Defocus", 's', Now, "Pause|Block|Allow"},
  {"Input/DigitalToAnalogTime", 'n', Now, "100..1000"},

  {"Boot/Fast", 'b', NextLoad},
  {"Boot/Debugger", 'b', NextLoad},
  {"Boot/AwaitGDBClient", 'b', NextLoad},

  {"General/ShowStatusBar", 'b', Now},
  {"General/Rewind", 'b', Now},
  {"General/RunAhead", 'b', Now},
  {"General/AutoSaveMemory", 'b', Now},
  {"General/NoFilePrompt", 'b', NextLoad},

  {"Rewind/Length", 'n', Now, "10|20|40|80|160|320"},
  {"Rewind/Frequency", 'n', Now, "20|40|60|80|100|120"},
  {"Rewind/Mute", 'b', Now},

  {"Developer/DebugServerPort", 'n', Now, "1024..65535"},
  {"Developer/DebugServerEnabled", 'b', Now},
  {"Developer/HomebrewMode", 'b', NextLoad},
  {"Developer/DeterministicEntropy", 'b', NextLoad},
  {"Developer/ForceInterpreter", 'b', NextLoad},

  {"Nintendo64/ExpansionPak", 'b', NextLoad},
  {"Nintendo64/ControllerPakBankString", 's', NextLoad,
    "32KiB (Default)|128KiB (Datel 1Meg)|512KiB (Datel 4Meg)|1984KiB (Maximum)"},
  {"Nintendo64/Quality", 's', NextLoad, "SD|HD|UHD"},
  {"Nintendo64/Supersampling", 'b', NextLoad},
  {"Nintendo64/DisableVideoInterfaceProcessing", 'b', NextLoad},
  {"Nintendo64/WeaveDeinterlacing", 'b', NextLoad},
  #undef Now
  #undef NextLoad
  #undef NextStart
};

static auto findControlSetting(const string& path) -> const ControlSetting* {
  for(auto& setting : controlSettings) if(path == setting.path) return &setting;
  return nullptr;
}

//returns an error message, or nothing if the value is acceptable
static auto validateControlSetting(const ControlSetting& setting, const string& value) -> string {
  if(setting.type == 'b' && value != "true" && value != "false") return "expected true or false";
  if(setting.type == 'n' || setting.type == 'r') {
    u32 digits = 0, points = 0;
    for(u32 n : range(value.size())) {
      if(value[n] >= '0' && value[n] <= '9') { digits++; continue; }
      if(setting.type == 'r' && value[n] == '.' && !points++) continue;
      if(setting.type == 'r' && value[n] == '-' && n == 0) continue;
      return "expected a number";
    }
    if(!digits || digits > 9) return "expected a number";
  }
  if(!setting.allowed) return {};
  string allowed = setting.allowed;
  auto range = nall::split(allowed, "..", 1L);
  if(range.size() == 2) {
    if(value.real() >= range[0].real() && value.real() <= range[1].real()) return {};
    return {"expected a number from ", range[0], " to ", range[1]};
  }
  auto choices = nall::split(allowed, "|");
  if(std::ranges::find(choices, value) != choices.end()) return {};
  return {"expected one of: ", nall::merge(choices, ", ")};
}

auto Control::settingsList(const string& id, const Fields& arguments) -> void {
  Program::Guard guard;
  string prefix = arguments.empty() ? string{} : arguments[0];
  settings.process(false);
  Fields fields;
  std::function<void (const Markup::Node&, string)> scan = [&](const Markup::Node& parent, string base) {
    for(const auto& node : parent) {
      string path{base, node.name()};
      if(path.ibeginsWith(prefix) && (node.size() == 0 || node.value())) fields.push_back(string{path, "=", node.value()});
      scan(node, {path, "/"});
    }
  };
  scan(settings, "");
  ok(id, fields);
}

//settings.set <path> <temporary|permanent> <value>
auto Control::settingsSet(const string& id, const Fields& arguments) -> void {
  if(arguments.size() != 3) return error(id, "expected: settings.set <path> <temporary|permanent> <value>");
  auto path = arguments[0], value = arguments[2];
  if(arguments[1] != "temporary" && arguments[1] != "permanent") return error(id, "expected: temporary or permanent");
  bool permanent = arguments[1] == "permanent";

  //these decide who is able to connect to ares, so they are left for the user to change.
  if(path.beginsWith("Developer/ControlServer") || path == "Developer/DebugServerUseIPv4") {
    return error(id, {path, " can only be changed from within ares"});
  }

  Program::Guard guard;
  settings.process(false);
  if(!settings[path]) return error(id, {"no such setting: ", path});
  if(auto setting = findControlSetting(path)) {
    if(auto message = validateControlSetting(*setting, value)) return error(id, {path, ": ", message});
  }
  if(path == "Video/Driver") {
    auto drivers = ruby::video.hasDrivers();
    if(std::ranges::find(drivers, value) == drivers.end()) {
      return error(id, {path, ": expected one of: ", nall::merge(drivers, ", ")});
    }
  }
  if(path == "Video/Shader" && value != "None" && !file::exists({locate("Shaders/"), value})) {
    return error(id, {"no such shader: ", locate("Shaders/"), value});
  }
  if(path == "Nintendo64/Supersampling" && value == "true" && settings.nintendo64.quality == "SD") {
    return error(id, {path, " requires Nintendo64/Quality to be HD or UHD"});
  }

  string when, ignored;
  auto previous = settings[path].value();
  auto actual = changeSetting(path, value, permanent, when);

  //drivers fall back to something they support when given a value which they do not.
  auto setting = findControlSetting(path);
  bool numeric = setting && (setting->type == 'n' || setting->type == 'r');
  bool accepted = numeric ? actual.real() == value.real() : actual == value;
  if(!accepted) {
    actual = changeSetting(path, previous, permanent, ignored);
    syncWidgets();
    return error(id, {path, ": \"", value, "\" is not supported here; it is still \"", actual, "\""});
  }

  //these options exclude each other: the settings window enforces the same rules.
  if(path == "Nintendo64/Supersampling" && value == "true") {
    changeSetting("Nintendo64/WeaveDeinterlacing", "false", permanent, ignored);
  }
  if((path == "Nintendo64/WeaveDeinterlacing" && value == "true") || (path == "Nintendo64/Quality" && value == "SD")) {
    changeSetting("Nintendo64/Supersampling", "false", permanent, ignored);
  }
  syncWidgets();
  if(permanent) settings.save();

  ok(id, {string{"value=", actual}, string{"applies=", when}});
}

auto Control::settingsRevert(const string& id) -> void {
  Program::Guard guard;
  settings.process(false);
  Fields fields;
  auto overrides = _overrides;
  _overrides.clear();
  for(auto& entry : overrides) {
    auto node = settings[entry.path];
    if(!node || node.value() != entry.temporary) continue;  //the user has since changed this setting
    string when;
    auto actual = changeSetting(entry.path, entry.original, true, when);
    fields.push_back(string{entry.path, "=", actual});
  }
  syncWidgets();
  ok(id, fields);
}

//returns the value which ares ended up using
auto Control::changeSetting(const string& path, string value, bool permanent, string& when) -> string {
  auto previous = settings[path].value();
  settings[path].setValue(value);
  { lock_guard<recursive_mutex> inputLock(program.inputMutex);
    settings.process(true);
  }
  bool live = applySetting(path);
  settings.process(false);
  auto actual = settings[path].value();

  auto setting = findControlSetting(path);
  if(live) when = "now";
  else if(setting && setting->when == ControlSetting::When::NextStart) when = "when ares next starts";
  else when = "when a game is next loaded";

  auto entry = std::ranges::find_if(_overrides, [&](auto& entry) { return entry.path == path; });
  if(permanent) {
    if(entry != _overrides.end()) _overrides.erase(entry);
  } else if(entry != _overrides.end()) {
    if(entry->temporary != previous) entry->original = previous;  //the user has since changed this setting
    entry->temporary = actual;
    if(entry->original == actual) _overrides.erase(entry);
  } else if(actual != previous) {
    _overrides.push_back({path, previous, actual});
  }
  return actual;
}

//returns true if the new value is already in effect
auto Control::applySetting(const string& path) -> bool {
  auto& video = settings.video;
  if(path == "Video/Driver") {
    program.videoDriverUpdate();
    presentation.viewport.setPresenting(emulator && ruby::video.driver() != "None");
  }
  if(path == "Video/Monitor") program.videoMonitorUpdate();
  if(path == "Video/Format") program.videoFormatUpdate();
  if(path == "Video/Exclusive") ruby::video.setExclusive(video.exclusive);
  if(path == "Video/PresentSRGB") ruby::video.setForceSRGB(video.forceSRGB);
  if(path == "Video/ThreadedRenderer") ruby::video.setThreadedRenderer(video.threadedRenderer);
  if(path == "Video/NativeFullScreen") ruby::video.setNativeFullScreen(video.nativeFullScreen);
  if(path == "Video/Flush") ruby::video.setFlush(video.flush);
  if(path == "Video/Shader") {
    ruby::video.setShader(video.shader == "None" ? video.shader : string{locate("Shaders/"), video.shader});
  }
  if(path == "Video/AspectCorrectionMode" || path == "Video/AdaptiveSizing") {
    if(video.adaptiveSizing && !ruby::video.fullScreen() && !presentation.fullScreen()) presentation.resizeWindow();
  }
  if(path == "Video/AutoCentering") {
    if(video.autoCentering && !ruby::video.fullScreen() && !presentation.fullScreen()) presentation.resizeWindow();
  }
  if(path == "Video/Luminance" || path == "Video/Saturation" || path == "Video/Gamma") program.paletteUpdate();
  if(emulator) {
    if(path == "Video/ColorBleed") emulator->setColorBleed(video.colorBleed);
    if(path == "Video/ColorEmulation") emulator->setBoolean("Color Emulation", video.colorEmulation);
    if(path == "Video/InterframeBlending") emulator->setBoolean("Interframe Blending", video.interframeBlending);
    if(path == "Video/Deinterlacing") emulator->setDeinterlacing(video.deinterlacing);
    if(path == "Video/Overscan") emulator->setOverscan(video.overscan);
    if(path == "Video/PixelAccuracy") emulator->setBoolean("Pixel Accuracy", video.pixelAccuracy);
  }

  if(path == "Audio/Device") program.audioDeviceUpdate();
  if(path == "Audio/Frequency") program.audioFrequencyUpdate();
  if(path == "Audio/Latency") program.audioLatencyUpdate();
  if(path == "Video/Blocking" || path == "Audio/Blocking" || path == "Audio/Dynamic") setFast(program.fastForwarding);

  if(path == "General/ShowStatusBar") {
    presentation.showStatusBarSetting.setChecked(settings.general.showStatusBar).doToggle();
  }
  if(path == "General/RunAhead") program.runAheadUpdate();
  if(path == "General/Rewind" || path == "Rewind/Length" || path == "Rewind/Frequency") program.rewindReset();

  if(path.beginsWith("Developer/DebugServer")) {
    nall::GDB::server.close();
    if(settings.developer.debugServerEnabled && emulator) {
      nall::GDB::server.open(settings.developer.debugServerPort, settings.developer.debugServerUseIPv4);
    }
  }

  if(path.beginsWith("VirtualPad") || path.beginsWith("VirtualMouse") || path.beginsWith("Hotkey/") || path.find("/Input/")) {
    inputManager.bind();
    return true;
  }

  auto setting = findControlSetting(path);
  return setting && setting->when == ControlSetting::When::Now;
}

//menus and the settings window only read settings when they are created
auto Control::syncWidgets() -> void {
  auto& video = settings.video;
  presentation.muteAudioSetting.setChecked(settings.audio.mute);
  presentation.videoAdaptiveSizing.setChecked(video.adaptiveSizing);
  presentation.videoAutoCentering.setChecked(video.autoCentering);
  if(video.output == "Scale") presentation.videoOutputScale.setChecked();
  if(video.output == "Integer") presentation.videoOutputIntegerScale.setChecked();
  if(video.output == "Stretch") presentation.videoOutputStretch.setChecked();
  if(video.aspectCorrection == "None") presentation.videoAspectCorrectionNone.setChecked();
  if(video.aspectCorrection == "Standard") presentation.videoAspectCorrectionStandard.setChecked();
  if(video.aspectCorrection == "Anamorphic") presentation.videoAspectCorrectionAnamorphic.setChecked();

  if(!program.settingsWindowConstructed || !settingsWindow.initialized) return;
  auto percent = [](HorizontalSlider& slider, Label& label, f64 position, u32 offset = 0) {
    slider.setPosition(position + 0.5);
    label.setText({offset + slider.position(), "%"});
  };
  percent(videoSettings.luminanceSlider, videoSettings.luminanceValue, video.luminance * 100.0);
  percent(videoSettings.saturationSlider, videoSettings.saturationValue, video.saturation * 100.0);
  percent(videoSettings.gammaSlider, videoSettings.gammaValue, (video.gamma - 1.0) * 100.0, 100);
  videoSettings.colorBleedOption.setChecked(video.colorBleed);
  videoSettings.colorEmulationOption.setChecked(video.colorEmulation);
  videoSettings.interframeBlendingOption.setChecked(video.interframeBlending);
  videoSettings.overscanOption.setChecked(video.overscan);
  videoSettings.pixelAccuracyOption.setChecked(video.pixelAccuracy);
  videoSettings.videoRefresh();
  percent(audioSettings.volumeSlider, audioSettings.volumeValue, settings.audio.volume * 100.0);
  percent(audioSettings.balanceSlider, audioSettings.balanceValue, settings.audio.balance * 50.0 + 50.0);
  audioSettings.audioRefresh();
  optionSettings.runAhead.setChecked(settings.general.runAhead);
  optionSettings.autoSaveMemory.setChecked(settings.general.autoSaveMemory);
  optionSettings.rewind.setChecked(settings.general.rewind);
  developerSettings.enabled.setChecked(settings.developer.debugServerEnabled);
  developerSettings.homebrewMode.setChecked(settings.developer.homebrewMode);
  developerSettings.deterministicEntropy.setChecked(settings.developer.deterministicEntropy);
  developerSettings.forceInterpreter.setChecked(settings.developer.forceInterpreter);
  coreSettings.nintendo64ExpansionPakOption.setChecked(settings.nintendo64.expansionPak);
  coreSettings.disableVideoInterfaceProcessingOption.setChecked(settings.nintendo64.disableVideoInterfaceProcessing);
  coreSettings.weaveDeinterlacingOption.setChecked(settings.nintendo64.weaveDeinterlacing);
  coreSettings.renderSupersamplingOption.setChecked(settings.nintendo64.supersampling);
  if(settings.nintendo64.quality == "SD") coreSettings.renderQuality1x.setChecked();
  if(settings.nintendo64.quality == "HD") coreSettings.renderQuality2x.setChecked();
  if(settings.nintendo64.quality == "UHD") coreSettings.renderQuality4x.setChecked();
}

auto Control::hideOverrides() -> void {
  std::erase_if(_overrides, [](auto& entry) {
    auto node = settings[entry.path];
    if(!node || node.value() != entry.temporary) return true;  //the user has since changed this setting
    node.setValue(entry.original);
    return false;
  });
}

auto Control::showOverrides() -> void {
  for(auto& entry : _overrides) settings[entry.path].setValue(entry.temporary);
}
