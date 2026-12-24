#if defined(Hiro_Viewport)

auto mViewport::allocate() -> pObject* {
  return new pViewport(*this);
}

//

auto mViewport::handle() const -> uintptr_t {
  return signal(handle);
}

auto mViewport::presenting() const -> bool {
  return state.presenting;
}

//set while an external renderer is drawing into the viewport, so that the toolkit does not paint over it.
auto mViewport::setPresenting(bool presenting) -> type& {
  state.presenting = presenting;
  return *this;
}

#endif
