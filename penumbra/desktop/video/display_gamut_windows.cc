#include "penumbra/desktop/video/display_gamut_windows.h"

#include <dxgi.h>
#include <dxgi1_6.h>
#include <minwindef.h>
#include <windef.h>
#include <winerror.h>
#include <winuser.h>
#include <wrl/client.h>

#include <optional>

#include "penumbra/desktop/video/display_gamut.h"
#include "penumbra/desktop/video/overlay_frame.h"

namespace penumbra::desktop {
namespace {

using Microsoft::WRL::ComPtr;

std::optional<DXGI_OUTPUT_DESC1> DescribeOutput(HMONITOR monitor) {
  ComPtr<IDXGIFactory1> factory;
  if (FAILED(CreateDXGIFactory1(
          IID_IDXGIFactory1,
          reinterpret_cast<void**>(factory.GetAddressOf())))) {
    return std::nullopt;
  }
  ComPtr<IDXGIAdapter1> adapter;
  for (UINT i = 0; factory->EnumAdapters1(i, &adapter) == S_OK; ++i) {
    ComPtr<IDXGIOutput> output;
    for (UINT j = 0; adapter->EnumOutputs(j, &output) == S_OK; ++j) {
      ComPtr<IDXGIOutput6> detailed;
      DXGI_OUTPUT_DESC1 description{};
      if (SUCCEEDED(output.As(&detailed)) &&
          SUCCEEDED(detailed->GetDesc1(&description)) &&
          description.Monitor == monitor) {
        return description;
      }
    }
  }
  return std::nullopt;
}

}

DisplayPrimaries PrimariesOfOutput(const DXGI_OUTPUT_DESC1& output) {
  return {.red = {.x = output.RedPrimary[0], .y = output.RedPrimary[1]},
          .green = {.x = output.GreenPrimary[0], .y = output.GreenPrimary[1]},
          .blue = {.x = output.BluePrimary[0], .y = output.BluePrimary[1]}};
}

OverlayGamut ReadWindowsDisplayGamut(void* window_handle) {
  if (window_handle == nullptr) {
    return OverlayGamut::kSrgb;
  }
  const std::optional<DXGI_OUTPUT_DESC1> output =
      DescribeOutput(MonitorFromWindow(static_cast<HWND>(window_handle),
                                       MONITOR_DEFAULTTONEAREST));
  return output.has_value()
             ? ClassifyDisplayPrimaries(PrimariesOfOutput(*output))
             : OverlayGamut::kSrgb;
}

}
