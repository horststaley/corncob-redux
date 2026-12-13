#include "physical_keys.h"
#include <GLFW/glfw3.h>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif // WIN32_LEAN_AND_MEAN
#ifndef NOMINMAX
#define NOMINMAX
#endif // NOMINMAX
#include <windows.h>
#define GLFW_EXPOSE_NATIVE_WIN32
#include <GLFW/glfw3native.h>
#endif // _WIN32

namespace corncob::platform {

#ifdef _WIN32

namespace {

WNDPROC glfw_procedure{nullptr};
bool tracking{false};
bool left_shift{false};
bool right_shift{false};

LRESULT CALLBACK shift_procedure(HWND const handle, UINT const message, WPARAM const wparam, LPARAM const lparam) {
  /// Raw keyboard input arrives before Windows turns Shift+numpad into arrows, so it has no fake Shift releases
  if(message == WM_INPUT) {
    RAWINPUTHEADER header{};
    UINT size{sizeof(header)};
    if(GetRawInputData(reinterpret_cast<HRAWINPUT>(lparam), RID_HEADER, &header, &size, sizeof(RAWINPUTHEADER)) == sizeof(header)
      && header.dwType == RIM_TYPEKEYBOARD) {
      RAWINPUT input{};
      size = sizeof(input);
      if(GetRawInputData(reinterpret_cast<HRAWINPUT>(lparam), RID_INPUT, &input, &size, sizeof(RAWINPUTHEADER)) != static_cast<UINT>(-1)) {
        auto const &keyboard{input.data.keyboard};
        bool const down{(keyboard.Flags & RI_KEY_BREAK) == 0};
        // Keyboards' own fake Shifts, sent around the arrow keys, carry the E0 prefix; the real Shift keys never do.
        if((keyboard.Flags & RI_KEY_E0) == 0) {
          if(keyboard.MakeCode == 0x2a) left_shift = down;
          if(keyboard.MakeCode == 0x36) right_shift = down;
        }
      }
      // Not passed on: GLFW reads every raw packet as mouse movement while it has raw mouse motion on.
      return DefWindowProcW(handle, message, wparam, lparam);
    }
  } else if(message == WM_KILLFOCUS) {
    left_shift = false;
    right_shift = false;
  }
  return CallWindowProcW(glfw_procedure, handle, message, wparam, lparam);
}

} // anonymous namespace

void track_physical_shift(GLFWwindow *const window) {
  if(tracking || window == nullptr) return;
  HWND const handle{glfwGetWin32Window(window)};
  if(handle == nullptr) return;
  RAWINPUTDEVICE const device{
    .usUsagePage{0x01},                                                        // Generic desktop
    .usUsage{0x06},                                                            // Keyboard
    .dwFlags{0},                                                               // Keep the usual key messages for GLFW.
    .hwndTarget{handle},
  };
  if(!RegisterRawInputDevices(&device, 1, sizeof(device))) return;
  glfw_procedure = reinterpret_cast<WNDPROC>(SetWindowLongPtrW(handle, GWLP_WNDPROC, reinterpret_cast<LONG_PTR>(&shift_procedure)));
  if(glfw_procedure == nullptr) return;
  left_shift = (GetAsyncKeyState(VK_LSHIFT) & 0x8000) != 0;
  right_shift = (GetAsyncKeyState(VK_RSHIFT) & 0x8000) != 0;
  tracking = true;
}
std::optional<bool> physical_shift(int const glfw_key) {
  if(!tracking) return std::nullopt;
  if(glfw_key == GLFW_KEY_LEFT_SHIFT) return left_shift;
  if(glfw_key == GLFW_KEY_RIGHT_SHIFT) return right_shift;
  return std::nullopt;
}

#else // _WIN32

void track_physical_shift(GLFWwindow *) {}
std::optional<bool> physical_shift(int) {
  return std::nullopt;
}

#endif // _WIN32

} // namespace corncob::platform
