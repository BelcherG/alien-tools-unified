#include "Aurora.h"

#include <d3d11.h>
#include <dcomp.h>
#include <wrl/client.h>

#include <algorithm>
#include <cmath>
#include <format>
#include <functional>
#include <numbers>
#include <vector>

#include "Log.h"

#pragma comment(lib, "d3d11.lib")
#pragma comment(lib, "dcomp.lib")

using Microsoft::WRL::ComPtr;

namespace {

constexpr int kWidth = 768, kHeight = 256; // Of a picture. It is soft, so it can be enlarged.
constexpr int kLayers = 3;
constexpr float kFadeSeconds = 0.6f;
constexpr UINT_PTR kFadeTimerId = 100, kMoveTimerId = 101;
constexpr UINT kMoveMs = 30;
constexpr float kPi = std::numbers::pi_v<float>;

struct Color { float r, g, b; };
struct Layer {
    Color low, high;       // At the bright lower edge, and where it fades out above.
    float seed, strength;
    float top, height;     // Parts of the window's height.
    float drift, seconds;  // Movement to each side, as a part of the window's width, and the time for all of it.
    float dimmest;         // Lowest opacity while its brightness swings.
};
constexpr Layer kLayer[kLayers] = {
    { { 0.10f, 0.85f, 0.62f }, { 0.10f, 0.35f, 0.85f }, 0.0f, 1.00f, -0.10f, 0.95f, 0.10f, 47.0f, 0.60f },
    { { 0.20f, 0.60f, 0.95f }, { 0.50f, 0.20f, 0.85f }, 2.1f, 0.80f, 0.05f, 0.90f, 0.13f, 61.0f, 0.40f },
    { { 0.62f, 0.25f, 0.90f }, { 0.85f, 0.25f, 0.60f }, 4.4f, 0.65f, -0.20f, 0.90f, 0.09f, 37.0f, 0.30f },
};

// A curtain of light: a wavy lower edge, long fading rays above it.
std::vector<UINT32> Curtain(const Layer& layer) {
    std::vector<UINT32> pixels(static_cast<size_t>(kWidth) * kHeight);
    for (int x = 0; x < kWidth; ++x) {
        const float u = static_cast<float>(x) / kWidth, a = 2 * kPi * u + layer.seed;
        const float edge = 0.66f + 0.11f * std::sin(1.3f * a) + 0.06f * std::sin(2.9f * a + 1.0f) + 0.02f * std::sin(7.0f * a);
        const float rays = 0.72f + 0.14f * std::sin(11 * a + 2 * std::sin(2 * a)) + 0.09f * std::sin(23 * a + 1.7f) + 0.05f * std::sin(41 * a);
        const float length = 0.30f + 0.12f * std::sin(1.7f * a + 0.6f) + 0.04f * std::sin(9 * a);
        const float sides = std::pow(std::sin(kPi * u), 0.6f); // No hard edge at the ends.
        for (int y = 0; y < kHeight; ++y) {
            const float v = static_cast<float>(y) / (kHeight - 1), above = edge - v;
            const float glow = above >= 0 ? std::exp(-above / length * 1.6f) * (1 - std::exp(-above * 22)) + std::exp(-above * 22) * 0.75f
                                          : 0.75f * std::exp(above * 20);
            const float ends = std::clamp((std::min)(v, 1 - v) * 7.0f, 0.0f, 1.0f);
            const float light = std::clamp(glow * rays * sides * ends * layer.strength, 0.0f, 1.0f);
            const float mix = std::clamp(above / (length * 1.5f), 0.0f, 1.0f);
            // A fixed pattern of less than one step hides the bands that soft colors would show.
            const float dither = static_cast<float>((x * 5 + y * 3) % 8) / 8.0f;
            const auto channel = [&](float low, float high) { return static_cast<UINT32>((std::min)((low + (high - low) * mix) * light * 255 + dither * (light > 0.004f), 255.0f)); };
            const UINT32 r = channel(layer.low.r, layer.high.r), g = channel(layer.low.g, layer.high.g), b = channel(layer.low.b, layer.high.b);
            const UINT32 alpha = (std::max)({ static_cast<UINT32>(light * 255), r, g, b }); // Colors are already multiplied by it.
            pixels[static_cast<size_t>(y) * kWidth + x] = alpha << 24 | r << 16 | g << 8 | b;
        }
    }
    return pixels;
}

bool MotionAllowed() {
    BOOL on = TRUE;
    return !SystemParametersInfoW(SPI_GETCLIENTAREAANIMATION, 0, &on, 0) || on;
}

} // namespace

struct Aurora::Scene {
    ComPtr<ID3D11Device> d3d;
    ComPtr<ID3D11DeviceContext> context;
    ComPtr<IDCompositionDevice> device;
    ComPtr<IDCompositionTarget> target;
    ComPtr<IDCompositionVisual> root, sky, edge, card;
    ComPtr<IDCompositionEffectGroup> skyEffect;
    ComPtr<IDCompositionVisual> layers[kLayers];
    ComPtr<IDCompositionEffectGroup> layerEffects[kLayers];
    ComPtr<IDCompositionVisual> fills[2]; // Of the card's edge and the card.
    bool skyShown = false, fading = false;

    HRESULT Picture(int width, int height, const UINT32* pixels, ComPtr<IDCompositionSurface>& surface) {
        HRESULT hr = device->CreateSurface(width, height, DXGI_FORMAT_B8G8R8A8_UNORM, DXGI_ALPHA_MODE_PREMULTIPLIED, &surface);
        ComPtr<ID3D11Texture2D> texture;
        POINT at{};
        if (SUCCEEDED(hr))
            hr = surface->BeginDraw(nullptr, IID_PPV_ARGS(&texture), &at);
        if (FAILED(hr))
            return hr;
        const D3D11_BOX box{ static_cast<UINT>(at.x), static_cast<UINT>(at.y), 0, static_cast<UINT>(at.x + width), static_cast<UINT>(at.y + height), 1 };
        context->UpdateSubresource(texture.Get(), 0, &box, pixels, width * 4, 0);
        return surface->EndDraw();
    }

    HRESULT Fade(float from, float to) {
        ComPtr<IDCompositionAnimation> animation;
        HRESULT hr = device->CreateAnimation(&animation);
        if (SUCCEEDED(hr))
            hr = animation->AddCubic(0, from, (to - from) / kFadeSeconds, 0, 0);
        if (SUCCEEDED(hr))
            hr = animation->End(kFadeSeconds, to);
        return SUCCEEDED(hr) ? skyEffect->SetOpacity(animation.Get()) : hr;
    }
};

Aurora::Aurora(HWND window) : window_(window) {}
Aurora::~Aurora() = default;

bool Aurora::Build() {
    auto scene = std::make_unique<Scene>();
    auto& s = *scene;
    const auto create = [&](D3D_DRIVER_TYPE type) {
        return D3D11CreateDevice(nullptr, type, nullptr, D3D11_CREATE_DEVICE_BGRA_SUPPORT | D3D11_CREATE_DEVICE_SINGLETHREADED, nullptr, 0,
            D3D11_SDK_VERSION, &s.d3d, nullptr, &s.context);
    };
    // The software device only fills the pictures once; Windows shows them with its own. It loads no graphics driver here.
    HRESULT hr = create(D3D_DRIVER_TYPE_WARP);
    if (FAILED(hr))
        hr = create(D3D_DRIVER_TYPE_HARDWARE);
    ComPtr<IDXGIDevice> dxgi;
    const auto then = [&](auto step) {
        if (SUCCEEDED(hr))
            hr = step();
    };
    then([&] { return s.d3d.As(&dxgi); });
    then([&] { return DCompositionCreateDevice(dxgi.Get(), IID_PPV_ARGS(&s.device)); });
    then([&] { return s.device->CreateTargetForHwnd(window_, FALSE, &s.target); }); // FALSE: behind the controls.
    for (auto visual : { std::ref(s.root), std::ref(s.sky), std::ref(s.edge), std::ref(s.card), std::ref(s.fills[0]), std::ref(s.fills[1]) })
        then([&] { return s.device->CreateVisual(&visual.get()); });
    then([&] { return s.device->CreateEffectGroup(&s.skyEffect); });
    then([&] { return s.sky->SetEffect(s.skyEffect.Get()); });
    // AddVisual without a reference: FALSE puts the picture above all others, TRUE below them.
    for (int i = 0; i < kLayers; ++i) {
        ComPtr<IDCompositionSurface> picture;
        then([&] { return s.Picture(kWidth, kHeight, Curtain(kLayer[i]).data(), picture); });
        then([&] { return s.device->CreateVisual(&s.layers[i]); });
        then([&] { return s.layers[i]->SetContent(picture.Get()); });
        then([&] { return s.layers[i]->SetBitmapInterpolationMode(DCOMPOSITION_BITMAP_INTERPOLATION_MODE_LINEAR); });
        then([&] { return s.device->CreateEffectGroup(&s.layerEffects[i]); });
        then([&] { return s.layers[i]->SetEffect(s.layerEffects[i].Get()); });
        then([&] { return s.sky->AddVisual(s.layers[i].Get(), FALSE, nullptr); });
    }
    constexpr UINT32 kFill[] = { 0x1C1F2226, 0x90090D16 }; // A faint light edge, and the dark card. Already multiplied by alpha.
    IDCompositionVisual* const holders[] = { s.edge.Get(), s.card.Get() };
    for (int i = 0; i < 2; ++i) {
        ComPtr<IDCompositionSurface> pixel;
        const std::vector<UINT32> pixels(16 * 16, kFill[i]);
        then([&] { return s.Picture(16, 16, pixels.data(), pixel); });
        then([&] { return s.fills[i]->SetContent(pixel.Get()); });
        then([&] { return holders[i]->AddVisual(s.fills[i].Get(), FALSE, nullptr); });
        then([&] { return s.root->AddVisual(holders[i], FALSE, nullptr); });
    }
    then([&] { return s.target->SetRoot(s.root.Get()); });
    if (FAILED(hr)) {
        if (!failed_)
            Log::Warning(std::format(L"The background could not be drawn (0x{:08X}).", static_cast<unsigned>(hr)));
        failed_ = true;
        return false;
    }
    scene_ = std::move(scene);
    return true;
}

void Aurora::Show(bool background, bool aurora) {
    background_ = background;
    aurora_ = background && aurora;
    if (!aurora_)
        KillTimer(window_, kMoveTimerId);
    if (!background_) {
        KillTimer(window_, kFadeTimerId);
        scene_.reset(); // Removes everything from the window.
        return;
    }
    BOOL valid = TRUE;
    if (scene_ && (FAILED(scene_->device->CheckDeviceState(&valid)) || !valid))
        scene_.reset(); // The display driver was restarted.
    if (!scene_ && (failed_ || !Build()))
        return;
    auto& s = *scene_;
    if (aurora_ && (!s.skyShown || s.fading)) {
        KillTimer(window_, kFadeTimerId);
        if (!s.skyShown)
            s.root->AddVisual(s.sky.Get(), TRUE, nullptr); // Below the card.
        s.skyShown = true;
        s.fading = false;
        s.Fade(0, 1);
        if (MotionAllowed())
            SetTimer(window_, kMoveTimerId, kMoveMs, nullptr);
    } else if (!aurora_ && s.skyShown && !s.fading) {
        s.fading = true;
        s.Fade(1, 0);
        SetTimer(window_, kFadeTimerId, static_cast<UINT>(kFadeSeconds * 1000) + 50, nullptr);
    }
    Update();
}

bool Aurora::OnTimer(UINT_PTR id) {
    if (id == kMoveTimerId && scene_) {
        Move();
        scene_->device->Commit();
    }
    if (id != kFadeTimerId)
        return id == kMoveTimerId;
    KillTimer(window_, kFadeTimerId);
    if (!scene_ || !scene_->fading)
        return true;
    scene_->root->RemoveVisual(scene_->sky.Get()); // Otherwise Windows would keep drawing what cannot be seen.
    scene_->skyShown = scene_->fading = false;
    scene_->device->Commit();
    return true;
}

void Aurora::Place(SIZE client, const RECT& card) {
    if (client.cx == client_.cx && client.cy == client_.cy && EqualRect(&card, &card_))
        return;
    client_ = client;
    card_ = card;
    Update();
}

// Where everything is depends only on the time, so the aurora continues where it was.
void Aurora::Move() {
    const double seconds = MotionAllowed() ? GetTickCount64() / 1000.0 : 0;
    for (int i = 0; i < kLayers; ++i) {
        const auto& layer = kLayer[i];
        const auto swing = [&](double period) { return static_cast<float>(std::sin(2 * std::numbers::pi * std::fmod(seconds / period + i / 3.0, 1.0))); };
        const float middle = (1 + layer.dimmest) / 2;
        scene_->layers[i]->SetOffsetX(client_.cx * layer.drift * (swing(layer.seconds) - 2));
        scene_->layers[i]->SetOffsetY(client_.cy * (layer.top + 0.03f * swing(layer.seconds * 0.6)));
        scene_->layerEffects[i]->SetOpacity(middle + (1 - middle) * swing(layer.seconds * 0.37));
    }
}

void Aurora::Update() {
    if (!scene_ || client_.cx <= 0 || client_.cy <= 0)
        return;
    auto& s = *scene_;
    for (int i = 0; i < kLayers; ++i)
        s.layers[i]->SetTransform(D2D1::Matrix3x2F::Scale(client_.cx * (1 + 4 * kLayer[i].drift) / kWidth, client_.cy * kLayer[i].height / kHeight));
    Move();
    IDCompositionVisual* const holders[] = { s.edge.Get(), s.card.Get() };
    const float radius = 12.0f * GetDpiForWindow(window_) / 96.0f;
    for (int i = 0; i < 2; ++i) {
        const float cardWidth = static_cast<float>((std::max)(card_.right - card_.left - 2 * i, 0L)), cardHeight = static_cast<float>((std::max)(card_.bottom - card_.top - 2 * i, 0L));
        holders[i]->SetOffsetX(static_cast<float>(card_.left + i));
        holders[i]->SetOffsetY(static_cast<float>(card_.top + i));
        ComPtr<IDCompositionRectangleClip> clip;
        if (SUCCEEDED(s.device->CreateRectangleClip(&clip))) {
            clip->SetLeft(0.0f); // By default, it has no limits.
            clip->SetTop(0.0f);
            clip->SetRight(cardWidth);
            clip->SetBottom(cardHeight);
            clip->SetTopLeftRadiusX(radius); clip->SetTopLeftRadiusY(radius);
            clip->SetTopRightRadiusX(radius); clip->SetTopRightRadiusY(radius);
            clip->SetBottomLeftRadiusX(radius); clip->SetBottomLeftRadiusY(radius);
            clip->SetBottomRightRadiusX(radius); clip->SetBottomRightRadiusY(radius);
            holders[i]->SetClip(clip.Get());
        }
        // Slightly larger than the clip, so the picture's own soft edge is cut off.
        s.fills[i]->SetOffsetX(-0.05f * cardWidth);
        s.fills[i]->SetOffsetY(-0.05f * cardHeight);
        s.fills[i]->SetTransform(D2D1::Matrix3x2F::Scale(1.1f * cardWidth / 16, 1.1f * cardHeight / 16));
    }
    s.device->Commit();
}
