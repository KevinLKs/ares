#include <nall/tcptext/tcp-socket.hpp>

/// Lets a program on this computer drive ares: load games, hold inputs, step frames, capture frames and change settings.
///
/// Disabled by default ("Developer/ControlServerEnabled"). It only ever listens on the loopback interface ([::1]).
///
/// Protocol: UTF-8 lines. Fields are separated by tabs; "\\", "\t", "\n" and "\r" within a field are backslash-escaped.
///   first line from the client:  ares-control 1
///   request:                     <id> <command> [arguments...]
///   reply:                       <id> ok [key=value...]   or   <id> error <message>
/// Replies may arrive out of order: "step" only replies once its frames have been emulated.
///
/// Commands are executed on the main thread; frame(), input() and video() are called from the emulation threads.
struct Control : nall::TCP::Socket {
  static constexpr u32 Version = 1;

  //main thread
  auto refresh() -> void;  //open or close the server to match the current settings
  auto shutdown() -> void;
  auto poll() -> void;

  //called around serializing settings to disk, so that temporary changes are never saved
  auto hideOverrides() -> void;
  auto showOverrides() -> void;

  //any thread
  auto connected() const -> bool { return _connected; }
  auto stepping() const -> bool { return _steps > 0; }

  //emulation threads
  auto frame() -> void;
  auto input(ares::Node::Input::Input node) -> bool;
  auto video(const u32* data, u32 pitch, u32 width, u32 height) -> void;

protected:
  auto onData(const std::vector<u8>& data) -> void override;
  auto onConnect() -> void override {}
  auto onDisconnect() -> void override { _disconnected = true; }  //called from the socket thread

private:
  using Fields = std::vector<string>;

  struct Hold {
    string port;
    u32 frames = 0;  //0 = until released
    std::vector<std::pair<string, s64>> values;
  };

  struct Override {
    string path;
    string original;
    string temporary;
  };

  static auto escape(const string& text) -> string;
  static auto unescape(const string& text) -> string;
  auto ok(const string& id, const Fields& fields = {}) -> void;
  auto error(const string& id, const string& message) -> void;
  auto reply(const string& id, const string& status, const Fields& fields) -> void;

  auto line(const string& text) -> void;
  auto command(const string& id, const string& name, const Fields& arguments) -> void;
  auto resetClient() -> void;
  auto finishStep() -> void;
  auto cancelStep(const string& reason) -> void;
  auto setFast(bool fast) -> void;

  auto status(const string& id) -> void;
  auto load(const string& id, const Fields& arguments) -> void;
  auto inputs(const string& id) -> void;
  auto hold(const string& id, const Fields& arguments) -> void;
  auto step(const string& id, const Fields& arguments) -> void;
  auto screenshot(const string& id, const Fields& arguments) -> void;

  //settings.cpp
  auto settingsList(const string& id, const Fields& arguments) -> void;
  auto settingsSet(const string& id, const Fields& arguments) -> void;
  auto settingsRevert(const string& id) -> void;
  auto changeSetting(const string& path, string value, bool permanent, string& when) -> string;
  auto applySetting(const string& path) -> bool;
  auto syncWidgets() -> void;

  std::atomic<bool> _enabled{false};
  std::atomic<bool> _connected{false};
  std::atomic<bool> _disconnected{false};
  std::atomic<u32> _steps{0};
  std::atomic<u64> _frames{0};
  bool _greeted = false;
  bool _rejected = false;
  bool _fast = false;
  bool _fastStep = false;
  u32 _port = 0;
  string _stepID;
  std::string _buffer;
  std::vector<Override> _overrides;

  std::mutex _holdMutex;
  std::vector<Hold> _holds;

  std::mutex _videoMutex;
  std::vector<u32> _video;
  u32 _videoWidth = 0;
  u32 _videoHeight = 0;
};

extern Control control;
