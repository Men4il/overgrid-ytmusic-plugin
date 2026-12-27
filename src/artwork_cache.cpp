#include "artwork_cache.hpp"
#include "utf_util.hpp"

#include <windows.h>
#include <winhttp.h>
#include <wincodec.h>
#include <objbase.h>
#include <vector>
#include <algorithm>

namespace ytm {

ArtworkCache::~ArtworkCache() {
    stop();
}

void ArtworkCache::start(std::function<void()> on_updated) {
    if (running_.exchange(true)) return;
    on_updated_ = std::move(on_updated);
    workers_.reserve(kWorkerThreads);
    for (int i = 0; i < kWorkerThreads; ++i) {
        workers_.emplace_back([this]() { worker_loop(); });
    }
}

void ArtworkCache::stop() {
    if (!running_.exchange(false)) return;
    cv_.notify_all();
    for (auto& t : workers_) {
        if (t.joinable()) t.join();
    }
    workers_.clear();
    std::lock_guard<std::mutex> lk(mtx_);
    cache_.clear();
    lru_.clear();
    while (!pending_.empty()) pending_.pop();
}

ArtworkEntry ArtworkCache::get_or_fetch(const std::string& raw_url) {
    if (raw_url.empty()) return ArtworkEntry{};
    std::string upgraded = upgrade_artwork_url(raw_url, 226);
    const std::string& key = upgraded;
    uint64_t now = GetTickCount64();

    std::lock_guard<std::mutex> lk(mtx_);
    auto it = cache_.find(key);
    if (it != cache_.end()) {
        lru_.splice(lru_.begin(), lru_, it->second.second);
        ArtworkEntry& entry = it->second.first;
        // Allow retry after 15 seconds if a previous download transiently failed
        if (!entry.loaded && entry.fail_tick > 0 && (now - entry.fail_tick) > 15000) {
            entry.fail_tick = 0;
            pending_.push({key, upgraded, raw_url});
            cv_.notify_one();
        }
        return entry;
    }

    lru_.push_front(key);
    ArtworkEntry placeholder;
    cache_[key] = {placeholder, lru_.begin()};
    while (cache_.size() > kMaxEntries) {
        const std::string& victim = lru_.back();
        cache_.erase(victim);
        lru_.pop_back();
    }
    pending_.push({key, upgraded, raw_url});
    cv_.notify_one();
    return placeholder;
}

void ArtworkCache::worker_loop() {
    CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    while (running_.load()) {
        FetchJob job;
        {
            std::unique_lock<std::mutex> lk(mtx_);
            cv_.wait(lk, [this]() { return !running_.load() || !pending_.empty(); });
            if (!running_.load()) break;
            job = std::move(pending_.front());
            pending_.pop();
        }
        ArtworkEntry entry;
        bool ok = fetch_and_analyze(job.upgraded_url, entry);
        if (!ok && job.raw_url != job.upgraded_url && !job.raw_url.empty()) {
            ok = fetch_and_analyze(job.raw_url, entry);
        }
        if (ok) {
            {
                std::lock_guard<std::mutex> lk(mtx_);
                auto it = cache_.find(job.key);
                if (it != cache_.end()) {
                    it->second.first = entry;
                }
            }
            if (on_updated_) on_updated_();
        } else {
            std::lock_guard<std::mutex> lk(mtx_);
            auto it = cache_.find(job.key);
            if (it != cache_.end() && !it->second.first.loaded) {
                it->second.first.fail_tick = GetTickCount64();
            }
        }
    }
    CoUninitialize();
}

bool ArtworkCache::fetch_and_analyze(const std::string& url, ArtworkEntry& out) {
    std::wstring wurl = utf8_to_wide(url);
    URL_COMPONENTSW uc{};
    uc.dwStructSize = sizeof(uc);
    wchar_t host[256]{};
    wchar_t path[1536]{};
    uc.lpszHostName = host;
    uc.dwHostNameLength = 256;
    uc.lpszUrlPath = path;
    uc.dwUrlPathLength = 1536;
    if (!WinHttpCrackUrl(wurl.c_str(), 0, 0, &uc)) return false;

    HINTERNET hSession = WinHttpOpen(L"Mozilla/5.0 (Windows NT 10.0; Win64; x64) AppleWebKit/537.36 Chrome/126.0.0.0 Safari/537.36",
                                     WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY,
                                     WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
    if (!hSession) return false;
    WinHttpSetTimeouts(hSession, 4000, 4000, 5000, 5000);

    HINTERNET hConnect = WinHttpConnect(hSession, host, uc.nPort, 0);
    if (!hConnect) {
        WinHttpCloseHandle(hSession);
        return false;
    }

    DWORD flags = (uc.nScheme == INTERNET_SCHEME_HTTPS) ? WINHTTP_FLAG_SECURE : 0;
    HINTERNET hReq = WinHttpOpenRequest(hConnect, L"GET", path, nullptr, WINHTTP_NO_REFERER,
                                        WINHTTP_DEFAULT_ACCEPT_TYPES, flags);
    if (!hReq) {
        WinHttpCloseHandle(hConnect);
        WinHttpCloseHandle(hSession);
        return false;
    }

    std::vector<uint8_t> bytes;
    if (WinHttpSendRequest(hReq, WINHTTP_NO_ADDITIONAL_HEADERS, 0, WINHTTP_NO_REQUEST_DATA, 0, 0, 0) &&
        WinHttpReceiveResponse(hReq, nullptr)) {
        DWORD status = 0;
        DWORD status_sz = sizeof(status);
        WinHttpQueryHeaders(hReq, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
                            WINHTTP_HEADER_NAME_BY_INDEX, &status, &status_sz, WINHTTP_NO_HEADER_INDEX);
        if (status >= 200 && status < 300) {
            DWORD avail = 0;
            while (WinHttpQueryDataAvailable(hReq, &avail) && avail > 0) {
                if (bytes.size() + avail > 2 * 1024 * 1024) break;
                size_t old_sz = bytes.size();
                bytes.resize(old_sz + avail);
                DWORD read = 0;
                if (!WinHttpReadData(hReq, bytes.data() + old_sz, avail, &read)) {
                    bytes.resize(old_sz);
                    break;
                }
                bytes.resize(old_sz + read);
            }
        }
    }

    WinHttpCloseHandle(hReq);
    WinHttpCloseHandle(hConnect);
    WinHttpCloseHandle(hSession);

    if (bytes.size() < 64) return false;

    IWICImagingFactory* factory = nullptr;
    if (FAILED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER,
                                IID_PPV_ARGS(&factory))) || !factory) {
        return false;
    }

    bool ok = false;
    IWICStream* stream = nullptr;
    if (SUCCEEDED(factory->CreateStream(&stream)) && stream) {
        if (SUCCEEDED(stream->InitializeFromMemory(bytes.data(), static_cast<DWORD>(bytes.size())))) {
            IWICBitmapDecoder* decoder = nullptr;
            if (SUCCEEDED(factory->CreateDecoderFromStream(stream, nullptr, WICDecodeMetadataCacheOnDemand, &decoder)) && decoder) {
                IWICBitmapFrameDecode* frame = nullptr;
                if (SUCCEEDED(decoder->GetFrame(0, &frame)) && frame) {
                    // 1. Decode crisp 160x160 BGRA cover art for real HD GPU rendering
                    {
                        constexpr UINT kArtSize = 160;
                        IWICBitmapScaler* hd_scaler = nullptr;
                        if (SUCCEEDED(factory->CreateBitmapScaler(&hd_scaler)) && hd_scaler) {
                            if (SUCCEEDED(hd_scaler->Initialize(frame, kArtSize, kArtSize, WICBitmapInterpolationModeFant))) {
                                IWICFormatConverter* hd_conv = nullptr;
                                if (SUCCEEDED(factory->CreateFormatConverter(&hd_conv)) && hd_conv) {
                                    if (SUCCEEDED(hd_conv->Initialize(hd_scaler, GUID_WICPixelFormat32bppBGRA,
                                                                      WICBitmapDitherTypeNone, nullptr, 0.0, WICBitmapPaletteTypeCustom))) {
                                        auto pixels = std::make_shared<std::vector<uint8_t>>(kArtSize * kArtSize * 4);
                                        if (SUCCEEDED(hd_conv->CopyPixels(nullptr, kArtSize * 4,
                                                                          static_cast<UINT>(pixels->size()), pixels->data()))) {
                                            uint64_t h = fnv1a_64(url);
                                            out.image_id = (h == 0) ? 1ull : h;
                                            out.img_w = static_cast<int>(kArtSize);
                                            out.img_h = static_cast<int>(kArtSize);
                                            out.bgra = std::move(pixels);
                                        }
                                    }
                                    hd_conv->Release();
                                }
                            }
                            hd_scaler->Release();
                        }
                    }

                    // 2. Sample 16x16 to extract balanced dominant & vibrant accent colors
                    IWICBitmapScaler* scaler = nullptr;
                    if (SUCCEEDED(factory->CreateBitmapScaler(&scaler)) && scaler) {
                        if (SUCCEEDED(scaler->Initialize(frame, 16, 16, WICBitmapInterpolationModeFant))) {
                            IWICFormatConverter* conv = nullptr;
                            if (SUCCEEDED(factory->CreateFormatConverter(&conv)) && conv) {
                                if (SUCCEEDED(conv->Initialize(scaler, GUID_WICPixelFormat32bppBGRA,
                                                               WICBitmapDitherTypeNone, nullptr, 0.0, WICBitmapPaletteTypeCustom))) {
                                    uint8_t px[16 * 16 * 4]{};
                                    if (SUCCEEDED(conv->CopyPixels(nullptr, 16 * 4, sizeof(px), px))) {
                                        uint64_t rsum = 0, gsum = 0, bsum = 0, cnt = 0;
                                        uint8_t best_r = 255, best_g = 46, best_b = 85;
                                        int best_sat = -1;
                                        for (int i = 0; i < 16 * 16; ++i) {
                                            uint8_t b = px[i * 4 + 0];
                                            uint8_t g = px[i * 4 + 1];
                                            uint8_t r = px[i * 4 + 2];
                                            rsum += r; gsum += g; bsum += b; ++cnt;
                                            int mx = std::max({r, g, b});
                                            int mn = std::min({r, g, b});
                                            int sat = (mx - mn) * 2 + (mx > 48 && mx < 238 ? 44 : 0);
                                            if (sat > best_sat) {
                                                best_sat = sat;
                                                best_r = r; best_g = g; best_b = b;
                                            }
                                        }
                                        if (cnt > 0) {
                                            uint8_t dr = static_cast<uint8_t>(rsum / cnt);
                                            uint8_t dg = static_cast<uint8_t>(gsum / cnt);
                                            uint8_t db = static_cast<uint8_t>(bsum / cnt);
                                            out.dominant_argb = 0xFF000000u | (uint32_t(dr) << 16) | (uint32_t(dg) << 8) | db;
                                            out.accent_argb = 0xFF000000u | (uint32_t(best_r) << 16) | (uint32_t(best_g) << 8) | best_b;
                                            out.loaded = true;
                                            ok = true;
                                        }
                                    }
                                }
                                conv->Release();
                            }
                        }
                        scaler->Release();
                    }
                    frame->Release();
                }
                decoder->Release();
            }
        }
        stream->Release();
    }
    factory->Release();
    return ok;
}

} // namespace ytm
