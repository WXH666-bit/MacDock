#pragma once
#include "shell.h"
#include <d3d11.h>
#include <d2d1_1.h>
#include <dwrite.h>
#include <dxgi1_4.h>
#include <dcomp.h>
#include <deque>
#include <thread>
#include <condition_variable>
#include <mutex>

namespace dock {
constexpr UINT iconsReady = WM_APP + 11;
void check(HRESULT hr);
struct Style {
    bool light = lightTheme(), transparency = transparent();
    int quality = 1;
    Finish finish = Finish::Frosted;
};
struct Motion {
    float cursor = -1, amount = 1, bounce = 0, dragX = 0, insertionX = -1;
    int label = -1, pressed = -1, drag = -1, insertion = -1, clicked = -1;
};
struct Surface {
    ComPtr<IDXGISwapChain1> chain;
    ComPtr<IDCompositionTarget> target;
    ComPtr<IDCompositionVisual> visual;
    ComPtr<ID2D1Bitmap1> pixels;
    ComPtr<ID3D11RenderTargetView> output;
    int width = 0, height = 0;
};
class Graphics {
    struct Job {
        Item item;
        wstring id;
        int size;
    };
    struct Image {
        ComPtr<ID2D1Bitmap1> bitmap;
        Box crop;
        unsigned bytes = 0;
        uint64_t last = 0;
    };
    HWND notify;
    ComPtr<ID3D11Device> d3d;
    ComPtr<ID3D11VertexShader> vertex;
    ComPtr<ID3D11PixelShader> pixel;
    ComPtr<ID3D11Buffer> params;
    void material(Surface &, Box, float, float, bool, float);
    ComPtr<IDXGIDevice> dx;
    ComPtr<IDXGIFactory2> factory;
    ComPtr<IDCompositionDevice> composer;
    ComPtr<ID2D1Device> device;
    ComPtr<ID2D1DeviceContext> dc;
    ComPtr<IDWriteFactory> text;
    ComPtr<IDWriteTextFormat> font;
    ComPtr<ID2D1SolidColorBrush> brush;
    std::map<wstring, Image> cache;
    std::mutex mutex;
    std::condition_variable_any signal;
    std::deque<Job> jobs;
    std::map<wstring, Pixels> ready;
    std::jthread worker;
    void decode(std::stop_token stop);
    void icon(const Item &, Box, float, int);
    ID2D1SolidColorBrush *color(unsigned rgb, float a = 1);
    void rect(Box b, float radius, unsigned rgb, float a, float stroke = 0);
    void gradient(Box, float, unsigned, float, unsigned, float, float stroke = 0);
    void label(Box, const wstring &, unsigned);

  public:
    explicit Graphics(HWND);
    void receive();
    bool loaded() const;
    void resize(Surface &, HWND, int, int);
    void draw(Surface &, const Layout &, const Style &, const Motion &, const std::vector<Item> &,
              const Catalog &, float dpi, bool glass, const fs::path &capture = {});
    void save(Surface &, const fs::path &);
    size_t textureBytes() const;
    UINT64 gpuBytes(DXGI_MEMORY_SEGMENT_GROUP segment) const;
};
} // namespace dock
