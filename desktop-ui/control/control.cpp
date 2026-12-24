#include "../desktop-ui.hpp"
#include "settings.cpp"

Control control;

auto Control::refresh() -> void {
  u32 port = settings.developer.controlServerEnabled ? settings.developer.controlServerPort : 0;
  if(port == _port) return;
  if(_port) shutdown();
  //never use IPv4 here: nall::TCP::Socket binds IPv4 servers to every network interface.
  if(port) open(port, false);
  _enabled = port;
  _port = port;
}

auto Control::shutdown() -> void {
  if(!_port) return;
  _port = 0;
  _enabled = false;
  close();
  resetClient();
}

auto Control::poll() -> void {
  if(!_port) return;
  if(_disconnected.exchange(false)) resetClient();
  update();
  if(!emulator) cancelStep("the game was unloaded");
  finishStep();
}

auto Control::resetClient() -> void {
  _connected = false;
  _disconnected = false;
  _greeted = false;
  _rejected = false;
  _buffer.clear();
  _stepID = {};
  _steps = 0;
  if(_fast || _fastStep) { _fast = _fastStep = false; setFast(false); }
  std::lock_guard lock(_holdMutex);
  _holds.clear();
}

//

auto Control::escape(const string& text) -> string {
  return string{text}.replace("\\", "\\\\").replace("\t", "\\t").replace("\n", "\\n").replace("\r", "\\r");
}

auto Control::unescape(const string& text) -> string {
  std::string output;
  for(u32 n = 0; n < text.size(); n++) {
    char c = text[n];
    if(c == '\\' && n + 1 < text.size()) {
      c = text[++n];
      if(c == 't') c = '\t';
      else if(c == 'n') c = '\n';
      else if(c == 'r') c = '\r';
    }
    output.push_back(c);
  }
  return output.c_str();
}

auto Control::reply(const string& id, const string& status, const Fields& fields) -> void {
  string output{escape(id), "\t", status};
  for(auto& field : fields) output.append("\t", escape(field));
  output.append("\n");
  sendData((const u8*)output.data(), output.size());
}

auto Control::ok(const string& id, const Fields& fields) -> void { reply(id, "ok", fields); }
auto Control::error(const string& id, const string& message) -> void { reply(id, "error", {message}); }

auto Control::onData(const std::vector<u8>& data) -> void {
  if(_rejected) return;
  _buffer.append((const char*)data.data(), data.size());

  //any website can make a browser send requests to local ports: refuse anything that does not open with our greeting.
  if(!_greeted) {
    static const std::string greeting = {"ares-control 1\n"};
    auto length = std::min(_buffer.size(), greeting.size());
    if(_buffer.compare(0, length, greeting, 0, length) != 0) {
      _rejected = true;
      _buffer.clear();
      return disconnectClient();
    }
    if(length < greeting.size()) return;
    _buffer.erase(0, length);
    _greeted = true;
    _connected = true;
    ok("0", {string{"version=", ares::Version}, string{"protocol=", Version}});
  }

  //commands may show a dialog, which re-enters this function: remove each line before running it.
  while(true) {
    auto end = _buffer.find('\n');
    if(end == std::string::npos) break;
    auto text = _buffer.substr(0, end);
    _buffer.erase(0, end + 1);
    if(!text.empty() && text.back() == '\r') text.pop_back();
    if(!text.empty()) line(text.c_str());
  }
  if(_buffer.size() > 1_MiB) { _rejected = true; _buffer.clear(); disconnectClient(); }
}

auto Control::line(const string& text) -> void {
  Fields fields;
  for(auto& field : nall::split(text, "\t")) fields.push_back(unescape(field));
  if(fields.size() < 2) return error(fields.empty() ? string{"0"} : fields[0], "expected: <id> <command>");
  auto id = fields[0], name = fields[1];
  fields.erase(fields.begin(), fields.begin() + 2);
  command(id, name, fields);
}

auto Control::command(const string& id, const string& name, const Fields& arguments) -> void {
  if(name == "status") return status(id);
  if(Application::modal()) return error(id, "ares is waiting for someone to answer a dialog box");
  if(name == "cancel") { cancelStep("cancelled"); return ok(id); }
  if(_steps || _stepID) return error(id, "busy: a step is in progress");

  if(name == "settings.list") return settingsList(id, arguments);
  if(name == "settings.set") return settingsSet(id, arguments);
  if(name == "settings.revert") return settingsRevert(id);
  if(name == "load") return load(id, arguments);
  if(name == "quit") { ok(id); return program.requestQuit(); }

  if(!emulator) return error(id, "no game is loaded");

  if(name == "unload") {
    { std::lock_guard lock(_holdMutex); _holds.clear(); }
    program.unload();
    return ok(id);
  }
  if(name == "reset") {
    Program::Guard guard;
    emulator->root->power(true);
    return ok(id);
  }
  if(name == "pause" ) { program.pause(true);  return ok(id); }
  if(name == "resume") { program.pause(false); return ok(id); }
  if(name == "fast") {
    _fast = !arguments.empty() && arguments[0] == "true";
    setFast(_fast);
    return ok(id);
  }
  if(name == "inputs") return inputs(id);
  if(name == "input") return hold(id, arguments);
  if(name == "release") {
    std::lock_guard lock(_holdMutex);
    _holds.clear();
    return ok(id);
  }
  if(name == "step") return step(id, arguments);
  if(name == "screenshot") return screenshot(id, arguments);
  if(name == "state.save" || name == "state.load") {
    u32 slot = arguments.empty() ? 0 : arguments[0].natural();
    if(slot < 1 || slot > 9) return error(id, "the slot must be 1 to 9");
    bool result = name == "state.save" ? program.stateSave(slot) : program.stateLoad(slot);
    return result ? ok(id) : error(id, {"unable to ", name == "state.save" ? "save" : "load", " slot ", slot});
  }
  error(id, {"unknown command: ", name});
}

//

auto Control::status(const string& id) -> void {
  Fields fields;
  fields.push_back(string{"dialog=", Application::modal()});
  fields.push_back(string{"loaded=", (bool)emulator});
  if(emulator && emulator->root && emulator->game) {
    fields.push_back(string{"system=", emulator->name});
    fields.push_back(string{"game=", emulator->game->location});
  }
  fields.push_back(string{"paused=", program.paused});
  fields.push_back(string{"stepping=", stepping()});
  fields.push_back(string{"debuggerHalted=", nall::GDB::server.isHalted()});
  fields.push_back(string{"fast=", program.fastForwarding});
  fields.push_back(string{"frame=", _frames.load()});
  fields.push_back(string{"framesPerSecond=", program.vblanksPerSecond.load()});
  { std::lock_guard lock(_videoMutex);
    fields.push_back(string{"width=", _videoWidth});
    fields.push_back(string{"height=", _videoHeight});
  }
  fields.push_back(string{"temporarySettings=", (u32)_overrides.size()});
  ok(id, fields);
}

//load <path> [system] [paused]
auto Control::load(const string& id, const Fields& arguments) -> void {
  if(arguments.empty()) return error(id, "expected: load <path> [system] [paused]");
  auto path = string{arguments[0]}.transform("\\", "/");
  auto system = arguments.size() > 1 ? arguments[1] : string{};
  bool paused = arguments.size() > 2 && arguments[2] == "true";
  if(!inode::exists(path)) return error(id, {"file not found: ", path});

  //Program::identify() asks the user when it is unsure; report the choices to the client instead.
  std::vector<std::shared_ptr<Emulator>> matches;
  if(system) {
    for(auto& emulator : emulators) if(emulator->name.iequals(system)) matches.push_back(emulator);
    if(matches.empty()) return error(id, {"unknown system: ", system});
  } else {
    for(auto& name : mia::identify(path)) {
      for(auto& emulator : emulators) {
        if(!emulator->configuration.visible || emulator->name != name) continue;
        if(std::ranges::find(matches, emulator) == matches.end()) matches.push_back(emulator);
      }
    }
    if(matches.empty()) return error(id, "unable to tell which system this game is for; specify the system");
    if(matches.size() > 1) {
      string names;
      for(auto& match : matches) names.append(names ? ", " : "", match->name);
      return error(id, {"this game matches several systems; specify one of: ", names});
    }
  }

  { std::lock_guard lock(_holdMutex); _holds.clear(); }
  { std::lock_guard lock(_videoMutex); _video.clear(); _videoWidth = _videoHeight = 0; }
  //holding the guard across both calls prevents any frames from running before the pause.
  Program::Guard guard;
  if(!program.load(matches.front(), path)) return error(id, "ares was unable to load this game");
  _frames = 0;
  if(paused) program.pause(true);
  ok(id, {string{"system=", emulator->name}, string{"paused=", program.paused}});
}

auto Control::inputs(const string& id) -> void {
  Program::Guard guard;
  Fields fields;
  for(auto& port : emulator->root->find<ares::Node::Port>()) {
    auto device = port->connected();
    if(!device) continue;
    string names;
    for(auto& input : device->find<ares::Node::Input::Input>()) {
      if(input->cast<ares::Node::Input::Rumble>()) continue;
      if(ares::Node::parent(input) != device) continue;
      names.append(names ? "," : "", input->name());
    }
    if(names) fields.push_back(string{port->name(), "/", device->name(), "=", names});
  }
  ok(id, fields);
}

//input <port> <frames> [name=value...]
//Takes over every input of the port: those which are not listed are released. Zero frames holds until "release".
auto Control::hold(const string& id, const Fields& arguments) -> void {
  if(arguments.size() < 2) return error(id, "expected: input <port> <frames> [name=value...]");
  Hold hold;
  hold.port = arguments[0];
  hold.frames = arguments[1].natural();

  Program::Guard guard;
  ares::Node::Peripheral device;
  for(auto& port : emulator->root->find<ares::Node::Port>()) {
    if(port->name() == hold.port) if(device = port->connected()) break;
  }
  if(!device) return error(id, {"nothing is connected to port: ", hold.port});

  auto nodes = device->find<ares::Node::Input::Input>();
  for(u32 index = 2; index < arguments.size(); index++) {
    auto pair = nall::split(arguments[index], "=", 1L);
    if(pair.size() != 2) return error(id, {"expected name=value: ", arguments[index]});
    bool found = false;
    for(auto& node : nodes) found |= node->name() == pair[0];
    if(!found) return error(id, {device->name(), " has no input named: ", pair[0]});
    hold.values.push_back({pair[0], pair[1].integer()});
  }

  std::lock_guard lock(_holdMutex);
  std::erase_if(_holds, [&](auto& other) { return other.port == hold.port; });
  _holds.push_back(hold);
  ok(id);
}

//step <frames> [fast]
auto Control::step(const string& id, const Fields& arguments) -> void {
  u32 frames = arguments.empty() ? 1 : arguments[0].natural();
  if(frames < 1 || frames > 36000) return error(id, "the number of frames must be 1 to 36000");
  program.pause(true);
  if(arguments.size() > 1 && arguments[1] == "true" && !_fast) {
    _fastStep = true;
    setFast(true);
  }
  _stepID = id;
  _steps = frames;
}

auto Control::finishStep() -> void {
  if(!_stepID || _steps) return;
  //frames are drawn by another thread: wait for the last one, so that a screenshot shows the state after the step.
  for(auto& screen : program.screens) if(screen->framePending()) return;
  if(_fastStep) { _fastStep = false; setFast(false); }
  auto id = _stepID;
  _stepID = {};
  ok(id, {string{"frame=", _frames.load()}});
}

auto Control::cancelStep(const string& reason) -> void {
  if(!_stepID) return;
  _steps = 0;
  if(_fastStep) { _fastStep = false; setFast(false); }
  auto id = _stepID;
  _stepID = {};
  error(id, reason);
}

auto Control::setFast(bool fast) -> void {
  Program::Guard guard;
  program.fastForwarding = fast;
  ruby::video.setBlocking(fast ? false : settings.video.blocking);
  ruby::audio.setBlocking(fast ? false : settings.audio.blocking);
  ruby::audio.setDynamic(fast ? false : settings.audio.dynamic);
}

//screenshot <path.png>
auto Control::screenshot(const string& id, const Fields& arguments) -> void {
  if(arguments.empty() || !arguments[0].iendsWith(".png")) return error(id, "expected: screenshot <path.png>");
  std::lock_guard lock(_videoMutex);
  if(_video.empty()) return error(id, "no frame has been drawn yet");
  if(!Encode::PNG::RGB8(arguments[0], _video.data(), _videoWidth * sizeof(u32), _videoWidth, _videoHeight)) {
    return error(id, {"unable to write: ", arguments[0]});
  }
  ok(id, {string{"width=", _videoWidth}, string{"height=", _videoHeight}, string{"frame=", _frames.load()}});
}

//

auto Control::frame() -> void {
  _frames++;
  if(!_connected) return;
  fflush(stdout);  //what the game printed must be readable as soon as its frame is finished
  { std::lock_guard lock(_holdMutex);
    std::erase_if(_holds, [](auto& hold) { return hold.frames && --hold.frames == 0; });
  }
  //the main thread may cancel the step at any time
  u32 steps = _steps;
  while(steps && !_steps.compare_exchange_weak(steps, steps - 1));
}

auto Control::input(ares::Node::Input::Input node) -> bool {
  if(!_connected) return false;
  std::lock_guard lock(_holdMutex);
  if(_holds.empty()) return false;
  if(node->cast<ares::Node::Input::Rumble>()) return false;
  auto port = ares::Node::parent(ares::Node::parent(node));
  if(!port) return false;
  for(auto& hold : _holds) {
    if(hold.port != port->name()) continue;
    s64 value = 0;
    for(auto& pair : hold.values) if(pair.first == node->name()) value = pair.second;
    if(auto button  = node->cast<ares::Node::Input::Button >()) button->setValue(value != 0);
    if(auto axis    = node->cast<ares::Node::Input::Axis   >()) axis->setValue(max(-32768, min(+32767, value)));
    if(auto trigger = node->cast<ares::Node::Input::Trigger>()) trigger->setValue(max(0, min(+32767, value)));
    return true;
  }
  return false;
}

auto Control::video(const u32* data, u32 pitch, u32 width, u32 height) -> void {
  if(!_enabled) return;
  std::lock_guard lock(_videoMutex);
  _video.resize(width * height);
  _videoWidth = width;
  _videoHeight = height;
  for(u32 y : range(height)) memory::copy<u32>(_video.data() + y * width, data + y * (pitch >> 2), width);
}
