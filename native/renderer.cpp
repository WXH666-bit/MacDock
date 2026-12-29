#include "renderer.h"
#include <d2d1_1helper.h>
#include <wincodec.h>
#include <system_error>
#include "glass_vs.h"
#include "glass_ps.h"
namespace dock {
using namespace D2D1;
void check(HRESULT hr) {
    if (FAILED(hr))
        throw std::system_error(int(hr), std::system_category());
}
static D2D1_RECT_F bounds(Box b) {
    return RectF(b.l, b.t, b.r, b.b);
}
static Box inset(Box b, float a) {
    return {b.l + a, b.t + a, b.r - a, b.b - a};
}
Graphics::Graphics(HWND window) : notify(window) {
    auto init = [&](D3D_DRIVER_TYPE driver) {
        return D3D11CreateDevice(nullptr, driver, nullptr, D3D11_CREATE_DEVICE_BGRA_SUPPORT, nullptr, 0,
                                 D3D11_SDK_VERSION, &d3d, nullptr, nullptr);
    };
    if (FAILED(init(D3D_DRIVER_TYPE_HARDWARE)))
        check(init(D3D_DRIVER_TYPE_WARP));
    check(d3d.As(&dx));
    ComPtr<IDXGIAdapter> adapter;
    check(dx->GetAdapter(&adapter));
    check(adapter->GetParent(IID_PPV_ARGS(&factory)));
    check(DCompositionCreateDevice(dx.Get(), IID_PPV_ARGS(&composer)));
    check(D2D1CreateDevice(dx.Get(), nullptr, &device));
    check(device->CreateDeviceContext(D2D1_DEVICE_CONTEXT_OPTIONS_NONE, &dc));
    dc->SetTextAntialiasMode(D2D1_TEXT_ANTIALIAS_MODE_GRAYSCALE);
    check(dc->CreateSolidColorBrush(ColorF(0u), &brush));
    check(DWriteCreateFactory(DWRITE_FACTORY_TYPE_SHARED, __uuidof(IDWriteFactory),
                              reinterpret_cast<IUnknown **>(text.GetAddressOf())));
    check(text->CreateTextFormat(L"Microsoft YaHei UI", nullptr, DWRITE_FONT_WEIGHT_MEDIUM,
                                 DWRITE_FONT_STYLE_NORMAL, DWRITE_FONT_STRETCH_NORMAL, 12.5f, L"zh-CN",
                                 &font));
    font->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_CENTER);
    font->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
    font->SetWordWrapping(DWRITE_WORD_WRAPPING_NO_WRAP);
    worker = std::jthread([this](std::stop_token st) { decode(st); });
}
void Graphics::decode(std::stop_token stop) {
    auto hr = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    while (!stop.stop_requested()) {
        std::unique_lock lock(mutex);
        if (!signal.wait(lock, stop, [&] { return !jobs.empty(); }))
            break;
        auto job = std::move(jobs.front());
        jobs.pop_front();
        lock.unlock();
        Pixels result;
        try {
            result = extract(job.item, job.size);
        } catch (const std::exception &) {
        }
        lock.lock();
        ready.emplace(job.id, std::move(result));
        lock.unlock();
        PostMessageW(notify, iconsReady, 0, 0);
    }
    if (SUCCEEDED(hr))
        CoUninitialize();
}
size_t Graphics::textureBytes() const {
    size_t n = 0;
    for (auto &[_, i] : cache)
        n += i.bytes;
    return n;
}
UINT64 Graphics::gpuBytes(DXGI_MEMORY_SEGMENT_GROUP segment) const {
    ComPtr<IDXGIAdapter> base;
    ComPtr<IDXGIAdapter3> adapter;
    DXGI_QUERY_VIDEO_MEMORY_INFO info{};
    if (FAILED(dx->GetAdapter(&base)) || FAILED(base.As(&adapter)) ||
        FAILED(adapter->QueryVideoMemoryInfo(0, segment, &info)))
        return 0;
    return info.CurrentUsage;
}
bool Graphics::loaded() const {
    for (auto &[_, i] : cache)
        if (!i.last)
            return false;
    return !cache.empty();
}
void Graphics::receive() {
    std::map<wstring, Pixels> updates;
    {
        std::lock_guard l(mutex);
        ready.swap(updates);
    }
    for (auto &[id, p] : updates) {
        auto &img = cache[id];
        img.last = GetTickCount64();
        if (!p.data.empty()) {
            auto props =
                BitmapProperties1(D2D1_BITMAP_OPTIONS_NONE,
                                  PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED));
            check(dc->CreateBitmap(SizeU(p.width, p.height), p.data.data(), p.width * 4, props, &img.bitmap));
            img.crop = p.content;
            img.bytes = p.width * p.height * 4;
        }
    }
    auto bytes = textureBytes();
    for (auto it = cache.begin(); it != cache.end() && (bytes > 8 * 1024 * 1024 || cache.size() > 192);) {
        auto &i = it->second;
        if (i.last && GetTickCount64() - i.last > 1000) {
            bytes -= i.bytes;
            it = cache.erase(it);
        } else
            ++it;
    }
}
void Graphics::resize(Surface &s, HWND window, int w, int h) {
    if (s.width == w && s.height == h)
        return;
    s.pixels.Reset();
    s.output.Reset();
    if (!s.chain) {
        DXGI_SWAP_CHAIN_DESC1 d{};
        d.Width = w;
        d.Height = h;
        d.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
        d.SampleDesc.Count = 1;
        d.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
        d.BufferCount = 2;
        d.SwapEffect = DXGI_SWAP_EFFECT_FLIP_SEQUENTIAL;
        d.AlphaMode = DXGI_ALPHA_MODE_PREMULTIPLIED;
        d.Scaling = DXGI_SCALING_STRETCH;
        check(factory->CreateSwapChainForComposition(d3d.Get(), &d, nullptr, &s.chain));
        check(composer->CreateTargetForHwnd(window, TRUE, &s.target));
        check(composer->CreateVisual(&s.visual));
        check(s.visual->SetContent(s.chain.Get()));
        check(s.target->SetRoot(s.visual.Get()));
        check(composer->Commit());
    } else
        check(s.chain->ResizeBuffers(2, w, h, DXGI_FORMAT_UNKNOWN, 0));
    ComPtr<IDXGISurface> buffer;
    check(s.chain->GetBuffer(0, IID_PPV_ARGS(&buffer)));
    auto props = BitmapProperties1(D2D1_BITMAP_OPTIONS_TARGET | D2D1_BITMAP_OPTIONS_CANNOT_DRAW,
                                   PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED));
    check(dc->CreateBitmapFromDxgiSurface(buffer.Get(), &props, &s.pixels));
    s.width = w;
    s.height = h;
}
ID2D1SolidColorBrush *Graphics::color(unsigned rgb, float a) {
    brush->SetColor(ColorF(rgb, a));
    return brush.Get();
}
void Graphics::rect(Box b, float radius, unsigned rgb, float a, float stroke) {
    auto r = RoundedRect(bounds(b), radius, radius);
    if (stroke)
        dc->DrawRoundedRectangle(r, color(rgb, a), stroke);
    else
        dc->FillRoundedRectangle(r, color(rgb, a));
}
void Graphics::gradient(Box b, float radius, unsigned top, float a, unsigned bottom, float z, float stroke) {
    D2D1_GRADIENT_STOP stops[] = {{0, ColorF(top, a)}, {1, ColorF(bottom, z)}};
    ComPtr<ID2D1GradientStopCollection> g;
    check(dc->CreateGradientStopCollection(stops, 2, &g));
    ComPtr<ID2D1LinearGradientBrush> br;
    check(dc->CreateLinearGradientBrush(LinearGradientBrushProperties(Point2F(0, b.t), Point2F(0, b.b)),
                                        g.Get(), &br));
    auto r = RoundedRect(bounds(b), radius, radius);
    if (stroke)
        dc->DrawRoundedRectangle(r, br.Get(), stroke);
    else
        dc->FillRoundedRectangle(r, br.Get());
}
void Graphics::label(Box b, const wstring &name, unsigned ink) {
    dc->DrawTextW(name.c_str(), UINT32(name.size()), font.Get(), bounds(b), color(ink),
                  D2D1_DRAW_TEXT_OPTIONS_CLIP);
}
void Graphics::icon(const Item &i, Box b, float alpha, int size) {
    wstring id = i.path + L"|" + i.icon + L"|" + std::to_wstring(i.iconIndex) + L":" + std::to_wstring(size);
    auto [it, inserted] = cache.try_emplace(id);
    if (inserted) {
        std::lock_guard lock(mutex);
        jobs.push_back({i, id, size});
        signal.notify_one();
    }
    auto &img = it->second;
    if (img.last)
        img.last = GetTickCount64();
    if (!img.bitmap) {
        gradient(b, b.width() * .23f, 0x79b9ff, alpha, 0x343f86, alpha);
        label(b, i.name.substr(0, 1), 0xffffff);
        return;
    }
    auto crop = img.crop;
    float factor = b.width() / std::max(crop.width(), crop.height());
    float padX = (b.width() - factor * crop.width()) / 2, dy = (b.height() - factor * crop.height()) / 2;
    auto dest = RectF(b.l + padX, b.t + dy, b.r - padX, b.b - dy);
    auto src = bounds(crop);
    dc->DrawBitmap(img.bitmap.Get(), &dest, alpha, D2D1_INTERPOLATION_MODE_LINEAR, &src);
}

void Graphics::material(Surface &s, Box b, float dpi, float cursor, bool light, float alpha) {
    struct Constants {
        Box rect;
        float scale, x, day, tint;
    } values{b, 1 / dpi, cursor, light ? 1.f : 0.f, alpha};
    if (!params) {
        check(d3d->CreateVertexShader(glass_vs, sizeof(glass_vs), nullptr, &vertex));
        check(d3d->CreatePixelShader(glass_ps, sizeof(glass_ps), nullptr, &pixel));
        D3D11_BUFFER_DESC desc{};
        desc.ByteWidth = sizeof(values);
        desc.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
        check(d3d->CreateBuffer(&desc, nullptr, &params));
    }
    if (!s.output) {
        ComPtr<ID3D11Texture2D> texture;
        check(s.chain->GetBuffer(0, IID_PPV_ARGS(&texture)));
        check(d3d->CreateRenderTargetView(texture.Get(), nullptr, &s.output));
    }
    ComPtr<ID3D11DeviceContext> ctx;
    d3d->GetImmediateContext(&ctx);
    D3D11_VIEWPORT viewport{0, 0, float(s.width), float(s.height), 0, 1};
    ctx->RSSetViewports(1, &viewport);
    ctx->UpdateSubresource(params.Get(), 0, nullptr, &values, 0, 0);
    ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    ctx->VSSetShader(vertex.Get(), nullptr, 0);
    ctx->PSSetShader(pixel.Get(), nullptr, 0);
    ctx->PSSetConstantBuffers(0, 1, params.GetAddressOf());
    ctx->OMSetRenderTargets(1, s.output.GetAddressOf(), nullptr);
    ctx->Draw(3, 0);
    ctx->OMSetRenderTargets(0, nullptr, nullptr);
}

void Graphics::draw(Surface &s, const Layout &l, const Style &style, const Motion &m,
                    const std::vector<Item> &items, const Catalog &catalog, float dpi, bool glass,
                    const fs::path &capture) {
    auto b = l.bar();
    bool light = style.light;
    unsigned ink = light ? 0x161821 : 0xfafaff;
    unsigned base = light ? 0xd2ddec : 0x171b27;
    int q = style.quality;
    bool floating = style.finish == Finish::Floating;
    bool liquid = style.finish == Finish::Liquid;
    float a = style.transparency ? (glass ? .16f : .20f) : 1.f;
    float offset = (1 - m.amount) * (l.peak + 30);
    bool shader = liquid && d3d->GetFeatureLevel() >= D3D_FEATURE_LEVEL_11_0;
    if (shader)
        material(s, {b.l, b.t + offset, b.r, b.b + offset}, dpi, m.cursor, light, a);
    dc->SetTarget(s.pixels.Get());
    dc->SetDpi(96 * dpi, 96 * dpi);
    dc->BeginDraw();
    dc->SetTransform(Matrix3x2F::Translation(0, offset));
    if (!shader)
        dc->Clear(ColorF(0u, 0));
    if (!shader && !floating) {
        // A stroke casts the shadow outside the plate without darkening the entire fill.
        for (int j = 1; j <= (q ? 4 : 1); j++) {
            float spread = float(j);
            auto shadow = inset(b, -spread);
            shadow.t += 1;
            shadow.b += 1;
            rect(shadow, 21 + spread, 0x070916, .068f / spread, 1.5f);
        }
        gradient(b, 21, light ? 0xffffff : 0x515870, std::min(1.f, a + .04f), base, a);
        gradient(inset(b, .45f), 20.55f, 0xffffff, liquid ? .78f : .53f, 0xffffff, .16f, .85f);
        if (liquid || (q == 2 && m.cursor >= 0)) {
            rect(inset(b, 1.45f), 19.55f, 0xd4edff, liquid ? .19f : .08f, 1.35f);
        }
    }
    if (items.empty())
        label(b, L"＋", ink);
    if (l.paged) {
        if (l.start)
            label({b.l, b.t, b.l + 28, b.b}, L"❮", ink);
        if (l.next < int(items.size()))
            label({b.r - 28, b.t, b.r, b.b}, L"❯", ink);
    }
    int px = std::clamp(int(std::ceil(l.peak * dpi / 32)) * 32, 64, 256);
    auto drawItem = [&](Slot slot, bool ghost) {
        int index = slot.index;
        auto &item = items[index];
        float alpha = m.drag == index && !ghost ? .2f : 1.f;
        if (ghost) {
            slot.x = m.dragX;
            slot.size = slot.base;
        }
        if (slot.line) {
            float x = slot.x;
            rect({x - .6f, b.t + 12, x + .6f, b.b - 12}, .6f, ink, .27f * alpha);
            rect({x + .6f, b.t + 13, x + 1.25f, b.b - 13}, .4f, 0xffffff, .32f * alpha);
            return;
        }
        float bottom = l.bottom + (ghost ? -11.f : 0.f) - (index == m.clicked ? m.bounce : 0);
        auto box = inset(slot.rect(bottom), slot.size * (index == m.pressed ? .093f : .036f));
        if (q > 0 || floating) {
            for (int k = 0; k < (q == 2 ? 6 : q ? 4 : 2); k++) {
                float half = box.width() * (.24f + .042f * k);
                dc->FillEllipse(Ellipse(Point2F(slot.x, box.b), half, 1.2f + .7f * k),
                                color(0x080c1a, alpha * .049f));
            }
        }
        icon(item, box, alpha, px);
        if (!ghost && catalog.apps.contains(key(item))) {
            dc->FillEllipse(Ellipse(Point2F(slot.x, b.b - 6), 2.7f, 2.7f),
                            color(light ? 0xffffff : 0x070916, .45f));
            dc->FillEllipse(Ellipse(Point2F(slot.x, b.b - 6), 2, 2), color(ink, .94f));
        }
        if (m.label == index && !ghost) {
            auto name = item.name;
            if (name.size() > 24)
                name = name.substr(0, 23) + L"…";
            ComPtr<IDWriteTextLayout> metrics;
            check(text->CreateTextLayout(name.c_str(), UINT32(name.size()), font.Get(), 310, 30, &metrics));
            DWRITE_TEXT_METRICS tm{};
            metrics->GetMetrics(&tm);
            float w = std::min(l.width - 4, tm.width + 24),
                  x = std::clamp(slot.x, w / 2 + 2, l.width - w / 2 - 2);
            float y = std::max(1.f, box.t - 36);
            Box bubble{x - w / 2, y, x + w / 2, y + 26};
            rect(inset(bubble, -1), 9, 0x000000, .16f);
            rect(bubble, 8, light ? 0xffffff : 0x20232a, .97f);
            rect(inset(bubble, .35f), 8, 0xffffff, .25f, .7f);
            label(bubble, name, ink);
        }
    };
    for (auto &slot : l.slots)
        drawItem(slot, false);
    if (m.insertion >= 0) {
        float x = m.insertionX;
        rect({x - 3, b.t + 9, x + 3, b.b - 9}, 3, 0x74bcff, .55f);
        rect({x - 1, b.t + 9, x + 1, b.b - 9}, 1, 0xffffff, 1);
    }
    for (auto &slot : l.slots)
        if (slot.index == m.drag)
            drawItem(slot, true);
    auto hr = dc->EndDraw();
    dc->SetTarget(nullptr);
    check(hr);
    if (!capture.empty())
        save(s, capture);
    check(s.chain->Present(0, 0));
}
// Test captures read only this app's premultiplied surface.
void Graphics::save(Surface &surface, const fs::path &path) {
    ComPtr<ID3D11Texture2D> back, read;
    check(surface.chain->GetBuffer(0, IID_PPV_ARGS(&back)));
    D3D11_TEXTURE2D_DESC desc{};
    back->GetDesc(&desc);
    desc.Usage = D3D11_USAGE_STAGING;
    desc.BindFlags = 0;
    desc.MiscFlags = 0;
    desc.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
    check(d3d->CreateTexture2D(&desc, nullptr, &read));
    ComPtr<ID3D11DeviceContext> ctx;
    d3d->GetImmediateContext(&ctx);
    ctx->CopyResource(read.Get(), back.Get());
    ComPtr<IWICImagingFactory> f;
    check(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&f)));
    ComPtr<IWICStream> stream;
    check(f->CreateStream(&stream));
    check(stream->InitializeFromFilename(path.c_str(), GENERIC_WRITE));
    ComPtr<IWICBitmapEncoder> enc;
    check(f->CreateEncoder(GUID_ContainerFormatPng, nullptr, &enc));
    check(enc->Initialize(stream.Get(), WICBitmapEncoderNoCache));
    ComPtr<IWICBitmapFrameEncode> frame;
    check(enc->CreateNewFrame(&frame, nullptr));
    check(frame->Initialize(nullptr));
    check(frame->SetSize(desc.Width, desc.Height));
    auto format = GUID_WICPixelFormat32bppBGRA;
    check(frame->SetPixelFormat(&format));
    D3D11_MAPPED_SUBRESOURCE data{};
    check(ctx->Map(read.Get(), 0, D3D11_MAP_READ, 0, &data));
    ComPtr<IWICBitmap> src;
    auto hr = f->CreateBitmapFromMemory(desc.Width, desc.Height, GUID_WICPixelFormat32bppPBGRA, data.RowPitch,
                                        data.RowPitch * desc.Height, static_cast<BYTE *>(data.pData), &src);
    if (SUCCEEDED(hr))
        hr = frame->WriteSource(src.Get(), nullptr);
    ctx->Unmap(read.Get(), 0);
    check(hr);
    check(frame->Commit());
    check(enc->Commit());
}
} // namespace dock
