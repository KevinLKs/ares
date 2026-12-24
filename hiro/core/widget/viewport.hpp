#if defined(Hiro_Viewport)
struct mViewport : mWidget {
  Declare(Viewport)

  auto handle() const -> uintptr_t;
  auto presenting() const -> bool;
  auto setPresenting(bool presenting = true) -> type&;

//private:
  struct State {
    bool presenting = false;
  } state;
};
#endif
