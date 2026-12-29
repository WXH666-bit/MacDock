#include "app.h"
#include <DispatcherQueue.h>
#include <windows.ui.composition.interop.h>
#include <winrt/Windows.System.h>
#include <winrt/Windows.UI.Composition.Desktop.h>

namespace dock {
namespace comp = winrt::Windows::UI::Composition;
namespace interop = ABI::Windows::UI::Composition::Desktop;

// A clipped underlay on the same HWND. The DirectComposition swap chain
// renders above it, with no rectangular system backdrop behind the corners.
struct Backdrop {
    comp::Compositor compositor;
    comp::Desktop::DesktopWindowTarget target{nullptr};
    comp::SpriteVisual visual{nullptr};
    comp::CompositionRoundedRectangleGeometry shape{nullptr};

    explicit Backdrop(HWND window) {
        BOOL on = TRUE;
        winrt::check_hresult(DwmSetWindowAttribute(window, DWMWA_USE_HOSTBACKDROPBRUSH, &on, sizeof(on)));
        auto bridge = compositor.as<interop::ICompositorDesktopInterop>();
        winrt::check_hresult(bridge->CreateDesktopWindowTarget(
            window, FALSE, reinterpret_cast<interop::IDesktopWindowTarget **>(winrt::put_abi(target))));
        visual = compositor.CreateSpriteVisual();
        shape = compositor.CreateRoundedRectangleGeometry();
        visual.Clip(compositor.CreateGeometricClip(shape));
        visual.Brush(compositor.CreateHostBackdropBrush());
        target.Root(visual);
    }
};

void View::syncBackdrop(Box b) {
    glass = false;
    const auto& style = app.style;
    if (style.finish == Finish::Floating || !style.quality || !style.transparency || blurUnavailable) {
        backdrop.reset();
        return;
    }
    try {
        if (!backdrop) {
            if (!app.queue && !winrt::Windows::System::DispatcherQueue::GetForCurrentThread()) {
                DispatcherQueueOptions options{sizeof(options), DQTYPE_THREAD_CURRENT, DQTAT_COM_NONE};
                ComPtr<ABI::Windows::System::IDispatcherQueueController> controller;
                winrt::check_hresult(CreateDispatcherQueueController(options, &controller));
                app.queue = controller;
            }
            backdrop = std::make_shared<Backdrop>(h);
        }
        // Inset the blur by a physical pixel to keep the antialiased rim clear.
        float top = b.t + (1 - m.amount) * (layout.peak + 30);
        float r = 21 * s.scale - 1;
        winrt::Windows::Foundation::Numerics::float2 size{b.width() * s.scale - 2, b.height() * s.scale - 2};
        backdrop->shape.Size(size);
        backdrop->shape.CornerRadius({r, r});
        backdrop->visual.Size(size);
        backdrop->visual.Offset({b.l * s.scale + 1, top * s.scale + 1, 0});
        backdrop->visual.Opacity(style.finish == Finish::Liquid ? .62f : .48f);
        glass = true;
    } catch (const winrt::hresult_error&) {
        backdrop.reset();
        blurUnavailable = true;
    }
}
} // namespace dock
