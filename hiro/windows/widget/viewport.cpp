#if defined(Hiro_Viewport)

namespace hiro {

auto pViewport::construct() -> void {
  hwnd = CreateWindow(L"hiroWidget", L"",
    WS_CHILD | WS_DISABLED,
    0, 0, 0, 0, _parentHandle(), nullptr, GetModuleHandle(0), 0);
  pWidget::construct();
}

auto pViewport::destruct() -> void {
  DestroyWindow(hwnd);
}

auto pViewport::handle() const -> uintptr_t {
  return (uintptr_t)hwnd;
}

auto pViewport::setDroppable(bool droppable) -> void {
  DragAcceptFiles(hwnd, droppable);
}

auto pViewport::setFocusable(bool focusable) -> void {
  //handled by windowProc()
}

//

auto pViewport::doMouseLeave() -> void {
  return self().doMouseLeave();
}

auto pViewport::doMouseMove(s32 x, s32 y) -> void {
  return self().doMouseMove({x, y});
}

auto pViewport::windowProc(HWND hwnd, UINT msg, WPARAM wparam, LPARAM lparam) -> maybe<LRESULT> {
  if(msg == WM_DROPFILES) {
    auto paths = DropPaths(wparam);
    if(!paths.empty()) self().doDrop(paths);
    return false;
  }

  if(msg == WM_KEYDOWN || msg == WM_SYSKEYDOWN || msg == WM_KEYUP || msg == WM_SYSKEYUP) {
    if(self().focusable()) return true;
  }

  if(msg == WM_ERASEBKGND) {
    return false;
  }

  if(msg == WM_PAINT) {
    //an external renderer owns the contents: painting here would race with (and overwrite) its last frame.
    //this is most visible with PrintWindow(), which requests a repaint and then captures the result.
    //after a resize, the old contents are stale (and may not be replaced while paused), so clear them once.
    RECT rc{};
    GetClientRect(hwnd, &rc);
    bool resized = rc.right != paintedWidth || rc.bottom != paintedHeight;
    paintedWidth = rc.right;
    paintedHeight = rc.bottom;
    if(self().presenting() && !resized) {
      ValidateRect(hwnd, nullptr);
      return true;
    }

    PAINTSTRUCT ps;
    BeginPaint(hwnd, &ps);
    auto brush = CreateSolidBrush(RGB(0, 0, 0));
    FillRect(ps.hdc, &rc, brush);
    DeleteObject(brush);
    EndPaint(hwnd, &ps);
    return true;
  }

  if(msg == WM_GETDLGCODE) {
    return DLGC_STATIC | DLGC_WANTCHARS;
  }

  if(msg == WM_LBUTTONDOWN) {
    if(self().focusable()) setFocused();
  }

  return pWidget::windowProc(hwnd, msg, wparam, lparam);
}

}

#endif
