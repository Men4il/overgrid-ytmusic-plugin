#include "ytm_engine.hpp"
#include "ytm_bridge_js.hpp"
#include "json_mini.hpp"
#include "utf_util.hpp"

#include <wrl.h>
#include <WebView2EnvironmentOptions.h>
#include <gdiplus.h>
#include <dwmapi.h>
#include <uxtheme.h>
#include <shellapi.h>
#include <shobjidl.h>
#include <commctrl.h>
#include <algorithm>
#include <atomic>

#ifndef DWMWA_USE_IMMERSIVE_DARK_MODE
#define DWMWA_USE_IMMERSIVE_DARK_MODE 20
#endif
#ifndef DWMWA_WINDOW_CORNER_PREFERENCE
#define DWMWA_WINDOW_CORNER_PREFERENCE 33
#endif
#ifndef DWMWCP_ROUND
#define DWMWCP_ROUND 2
#endif
#ifndef DWMWA_BORDER_COLOR
#define DWMWA_BORDER_COLOR 34
#endif

namespace ytm {

namespace {

constexpr UINT WM_YTM_EXEC = WM_APP + 101;
constexpr UINT WM_YTM_SHUTDOWN = WM_APP + 102;
constexpr UINT WM_YTM_WHEEL = WM_APP + 103;
constexpr UINT WM_YTM_DROP_SYNC = WM_APP + 104;
constexpr UINT_PTR TIMER_ZORDER_GUARD = 777;
constexpr UINT_PTR TIMER_DOCK_SYNC = 778;
constexpr UINT_PTR TIMER_DROP_HIDE = 779;

std::atomic<YtmEngine*> g_wheel_hook_engine{nullptr};

constexpr const wchar_t* kClsPanel        = L"OvergridYtmTransientPanelV4";
constexpr const wchar_t* kClsDropdown     = L"OvergridYtmCustomDropdownV4";
constexpr const wchar_t* kClsPopup        = L"OvergridYtmExtPopupV4";
constexpr const wchar_t* kClsDockPill     = L"OvergridYtmDockPillV4";
constexpr const wchar_t* kClsInlineSearch = L"OvergridYtmInlineSearchV4";
constexpr const wchar_t* kClsDropTarget   = L"OvergridYtmDropTargetV4";
constexpr const wchar_t* kClsAddPlaylist  = L"OvergridYtmAddPlaylistDlgV4";
constexpr const wchar_t* kClsAddTrack     = L"OvergridYtmAddTrackDlgV4";
constexpr const wchar_t* kClsSearch       = L"OvergridYtmSearchDlgV4";

enum CtrlId : int {
    ID_BTN_BACK = 1001,
    ID_BTN_RELOAD,
    ID_BTN_HOME,
    ID_BTN_TOGGLE_TOOLS,
    ID_BTN_SIGNIN,
    ID_BTN_CLOSE,
    ID_BTN_BROWSER_DROP,
    ID_BTN_RESCAN,
    ID_CHK_EXT_ENABLED,
    ID_BTN_EXT_DRAWER,
    ID_BTN_EXT_FILTER_DROP,
    ID_BTN_EXT_ADD_FOLDER,
    ID_BTN_EXT_APPLY,
    ID_BTN_EXT_CLOSE_DRAWER,
    ID_BTN_EXT_SCROLL_UP,
    ID_BTN_EXT_SCROLL_DN,
    ID_BTN_EXT_ROW_TOGGLE,
    ID_BTN_EXT_ROW_OPEN,
    ID_BTN_EXT_ROW_REMOVE,

    ID_PL_EDIT_URL = 2001,
    ID_PL_EDIT_TITLE,
    ID_PL_STATIC_ERR,
    ID_PL_BTN_OK,
    ID_PL_BTN_CANCEL,

    ID_TRK_EDIT_URL = 2051,
    ID_TRK_STATIC_ERR,
    ID_TRK_BTN_QUEUE,
    ID_TRK_BTN_PLAY,
    ID_TRK_BTN_CANCEL,

    ID_SRCH_EDIT = 2101,
    ID_SRCH_BTN_CLEAR,
    ID_SRCH_BTN_GO,
    ID_SRCH_BTN_CANCEL
};

#define DEFINE_WV2_HANDLER(Name, Iface, Sig, Args) \
template <typename Fn> \
class Name final : public Iface { \
    std::atomic<ULONG> ref_{1}; \
    Fn fn_; \
public: \
    explicit Name(Fn fn) : fn_(std::move(fn)) {} \
    ULONG STDMETHODCALLTYPE AddRef() override { return ++ref_; } \
    ULONG STDMETHODCALLTYPE Release() override { ULONG r = --ref_; if (r == 0) delete this; return r; } \
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID riid, void** ppv) override { \
        if (!ppv) return E_POINTER; \
        if (riid == IID_IUnknown || riid == __uuidof(Iface)) { *ppv = static_cast<Iface*>(this); AddRef(); return S_OK; } \
        *ppv = nullptr; return E_NOINTERFACE; \
    } \
    HRESULT STDMETHODCALLTYPE Invoke Sig override { return fn_ Args; } \
}; \
template <typename Fn> Iface* make_##Name(Fn&& fn) { return new Name<std::decay_t<Fn>>(std::forward<Fn>(fn)); }

DEFINE_WV2_HANDLER(EnvHandler, ICoreWebView2CreateCoreWebView2EnvironmentCompletedHandler,
                   (HRESULT hr, ICoreWebView2Environment* env), (hr, env))
DEFINE_WV2_HANDLER(CtrlHandler, ICoreWebView2CreateCoreWebView2ControllerCompletedHandler,
                   (HRESULT hr, ICoreWebView2Controller* ctrl), (hr, ctrl))
DEFINE_WV2_HANDLER(MsgHandler, ICoreWebView2WebMessageReceivedEventHandler,
                   (ICoreWebView2* sender, ICoreWebView2WebMessageReceivedEventArgs* args), (sender, args))
DEFINE_WV2_HANDLER(NavHandler, ICoreWebView2NavigationCompletedEventHandler,
                   (ICoreWebView2* sender, ICoreWebView2NavigationCompletedEventArgs* args), (sender, args))
DEFINE_WV2_HANDLER(AddExtHandler, ICoreWebView2ProfileAddBrowserExtensionCompletedHandler,
                   (HRESULT hr, ICoreWebView2BrowserExtension* ext), (hr, ext))
DEFINE_WV2_HANDLER(GetExtsHandler, ICoreWebView2ProfileGetBrowserExtensionsCompletedHandler,
                   (HRESULT hr, ICoreWebView2BrowserExtensionList* list), (hr, list))
DEFINE_WV2_HANDLER(ExtEnableHandler, ICoreWebView2BrowserExtensionEnableCompletedHandler,
                   (HRESULT hr), (hr))
DEFINE_WV2_HANDLER(ExtRemoveHandler, ICoreWebView2BrowserExtensionRemoveCompletedHandler,
                   (HRESULT hr), (hr))
DEFINE_WV2_HANDLER(NewWinHandler, ICoreWebView2NewWindowRequestedEventHandler,
                   (ICoreWebView2* sender, ICoreWebView2NewWindowRequestedEventArgs* args), (sender, args))
DEFINE_WV2_HANDLER(CloseReqHandler, ICoreWebView2WindowCloseRequestedEventHandler,
                   (ICoreWebView2* sender, IUnknown* args), (sender, args))
DEFINE_WV2_HANDLER(ScriptDialogHandler, ICoreWebView2ScriptDialogOpeningEventHandler,
                   (ICoreWebView2* sender, ICoreWebView2ScriptDialogOpeningEventArgs* args), (sender, args))

std::string extract_drop_text(IDataObject* pDataObj) {
    if (!pDataObj) return {};
    static const CLIPFORMAT cf_url_w = static_cast<CLIPFORMAT>(RegisterClipboardFormatW(L"UniformResourceLocatorW"));
    static const CLIPFORMAT cf_url_a = static_cast<CLIPFORMAT>(RegisterClipboardFormatW(L"UniformResourceLocator"));

    auto try_wide = [&](CLIPFORMAT cf) -> std::string {
        if (!cf) return {};
        FORMATETC fe{cf, nullptr, DVASPECT_CONTENT, -1, TYMED_HGLOBAL};
        STGMEDIUM sm{};
        if (SUCCEEDED(pDataObj->GetData(&fe, &sm))) {
            std::string out;
            if (sm.hGlobal) {
                const wchar_t* p = static_cast<const wchar_t*>(GlobalLock(sm.hGlobal));
                if (p) {
                    SIZE_T max_chars = GlobalSize(sm.hGlobal) / sizeof(wchar_t);
                    size_t len = wcsnlen(p, max_chars);
                    out = wide_to_utf8(std::wstring_view(p, len));
                    GlobalUnlock(sm.hGlobal);
                }
            }
            ReleaseStgMedium(&sm);
            out = trim_copy(out);
            if (!out.empty()) return out;
        }
        return {};
    };

    auto try_ansi = [&](CLIPFORMAT cf) -> std::string {
        if (!cf) return {};
        FORMATETC fe{cf, nullptr, DVASPECT_CONTENT, -1, TYMED_HGLOBAL};
        STGMEDIUM sm{};
        if (SUCCEEDED(pDataObj->GetData(&fe, &sm))) {
            std::string out;
            if (sm.hGlobal) {
                const char* p = static_cast<const char*>(GlobalLock(sm.hGlobal));
                if (p) {
                    SIZE_T max_chars = GlobalSize(sm.hGlobal);
                    size_t len = strnlen(p, max_chars);
                    out.assign(p, len);
                    GlobalUnlock(sm.hGlobal);
                }
            }
            ReleaseStgMedium(&sm);
            out = trim_copy(out);
            if (!out.empty()) return out;
        }
        return {};
    };

    if (std::string s = try_wide(cf_url_w); !s.empty()) return s;
    if (std::string s = try_wide(CF_UNICODETEXT); !s.empty()) return s;
    if (std::string s = try_ansi(cf_url_a); !s.empty()) return s;
    if (std::string s = try_ansi(CF_TEXT); !s.empty()) return s;
    return {};
}

bool has_drop_text_format(IDataObject* pDataObj) {
    if (!pDataObj) return false;
    static const CLIPFORMAT cf_url_w = static_cast<CLIPFORMAT>(RegisterClipboardFormatW(L"UniformResourceLocatorW"));
    static const CLIPFORMAT cf_url_a = static_cast<CLIPFORMAT>(RegisterClipboardFormatW(L"UniformResourceLocator"));
    CLIPFORMAT cfs[] = {cf_url_w, CF_UNICODETEXT, cf_url_a, CF_TEXT};
    for (CLIPFORMAT cf : cfs) {
        if (!cf) continue;
        FORMATETC fe{cf, nullptr, DVASPECT_CONTENT, -1, TYMED_HGLOBAL};
        if (pDataObj->QueryGetData(&fe) == S_OK) return true;
    }
    return false;
}

class YtmDropTarget final : public IDropTarget {
    std::atomic<ULONG> ref_{1};
    std::function<void(bool)> on_hover_;
    std::function<void(const std::string&)> on_drop_;
    bool can_accept_ = false;
public:
    YtmDropTarget(std::function<void(bool)> on_hover, std::function<void(const std::string&)> on_drop)
        : on_hover_(std::move(on_hover)), on_drop_(std::move(on_drop)) {}

    ULONG STDMETHODCALLTYPE AddRef() override { return ++ref_; }
    ULONG STDMETHODCALLTYPE Release() override {
        ULONG r = --ref_;
        if (r == 0) delete this;
        return r;
    }
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID riid, void** ppv) override {
        if (!ppv) return E_POINTER;
        if (riid == IID_IUnknown || riid == IID_IDropTarget) {
            *ppv = static_cast<IDropTarget*>(this);
            AddRef();
            return S_OK;
        }
        *ppv = nullptr;
        return E_NOINTERFACE;
    }

    HRESULT STDMETHODCALLTYPE DragEnter(IDataObject* pDataObj, DWORD, POINTL, DWORD* pdwEffect) override {
        can_accept_ = has_drop_text_format(pDataObj);
        if (pdwEffect) *pdwEffect = can_accept_ ? (*pdwEffect & (DROPEFFECT_COPY | DROPEFFECT_LINK) ? DROPEFFECT_COPY : DROPEFFECT_COPY) : DROPEFFECT_NONE;
        if (can_accept_ && on_hover_) on_hover_(true);
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE DragOver(DWORD, POINTL, DWORD* pdwEffect) override {
        if (pdwEffect) *pdwEffect = can_accept_ ? DROPEFFECT_COPY : DROPEFFECT_NONE;
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE DragLeave() override {
        can_accept_ = false;
        if (on_hover_) on_hover_(false);
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE Drop(IDataObject* pDataObj, DWORD, POINTL, DWORD* pdwEffect) override {
        std::string txt = extract_drop_text(pDataObj);
        can_accept_ = false;
        if (on_hover_) on_hover_(false);
        if (!txt.empty()) {
            if (pdwEffect) *pdwEffect = DROPEFFECT_COPY;
            if (on_drop_) on_drop_(txt);
        } else if (pdwEffect) {
            *pdwEffect = DROPEFFECT_NONE;
        }
        return S_OK;
    }
};

void apply_dark_window_style(HWND hwnd, bool round_corners = true) {
    BOOL dark = TRUE;
    DwmSetWindowAttribute(hwnd, DWMWA_USE_IMMERSIVE_DARK_MODE, &dark, sizeof(dark));
    if (round_corners) {
        DWORD pref = DWMWCP_ROUND;
        DwmSetWindowAttribute(hwnd, DWMWA_WINDOW_CORNER_PREFERENCE, &pref, sizeof(pref));
    }
    COLORREF border = RGB(56, 62, 84);
    DwmSetWindowAttribute(hwnd, DWMWA_BORDER_COLOR, &border, sizeof(border));
}

void set_ctrl_dark(HWND h) {
    if (h) SetWindowTheme(h, L"DarkMode_Explorer", nullptr);
}

std::string get_window_text_utf8(HWND h) {
    if (!h) return {};
    int len = GetWindowTextLengthW(h);
    if (len <= 0) return {};
    std::wstring ws(static_cast<size_t>(len + 1), L'\0');
    int got = GetWindowTextW(h, ws.data(), len + 1);
    ws.resize(static_cast<size_t>(std::max(0, got)));
    return wide_to_utf8(ws);
}

void add_round_rect(Gdiplus::GraphicsPath& path, Gdiplus::RectF r, float radius) {
    float d = radius * 2.0f;
    if (d > r.Width) d = r.Width;
    if (d > r.Height) d = r.Height;
    if (d <= 0.5f) {
        path.AddRectangle(r);
        return;
    }
    path.AddArc(r.X, r.Y, d, d, 180.0f, 90.0f);
    path.AddArc(r.X + r.Width - d, r.Y, d, d, 270.0f, 90.0f);
    path.AddArc(r.X + r.Width - d, r.Y + r.Height - d, d, d, 0.0f, 90.0f);
    path.AddArc(r.X, r.Y + r.Height - d, d, d, 90.0f, 90.0f);
    path.CloseFigure();
}

void fill_round_rect(Gdiplus::Graphics& g, Gdiplus::RectF r, float radius, Gdiplus::Brush& br) {
    Gdiplus::GraphicsPath path;
    add_round_rect(path, r, radius);
    g.FillPath(&br, &path);
}

void stroke_round_rect(Gdiplus::Graphics& g, Gdiplus::RectF r, float radius, Gdiplus::Pen& pen) {
    Gdiplus::GraphicsPath path;
    add_round_rect(path, r, radius);
    g.DrawPath(&pen, &path);
}

} // namespace

YtmEngine::YtmEngine(SettingsStore& settings, ArtworkCache& artwork)
    : settings_(settings), artwork_(artwork) {}

YtmEngine::~YtmEngine() {
    stop();
}

HINSTANCE YtmEngine::dll_hinstance() {
    HMODULE mod = nullptr;
    GetModuleHandleExW(
        GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
        reinterpret_cast<LPCWSTR>(&YtmEngine::dll_hinstance),
        &mod);
    return mod ? mod : GetModuleHandleW(nullptr);
}

void YtmEngine::unregister_all_classes() {
    HINSTANCE hinst = dll_hinstance();
    UnregisterClassW(kClsPanel, hinst);
    UnregisterClassW(kClsDropdown, hinst);
    UnregisterClassW(kClsPopup, hinst);
    UnregisterClassW(kClsDockPill, hinst);
    UnregisterClassW(kClsInlineSearch, hinst);
    UnregisterClassW(kClsDropTarget, hinst);
    UnregisterClassW(kClsAddPlaylist, hinst);
    UnregisterClassW(kClsAddTrack, hinst);
    UnregisterClassW(kClsSearch, hinst);
}

bool YtmEngine::start(NotifyFn on_state_changed, LogFn on_log) {
    if (running_.exchange(true)) return true;
    alive_token_ = std::make_shared<std::atomic<bool>>(true);
    on_state_changed_ = std::move(on_state_changed);
    on_log_ = std::move(on_log);

    {
        auto s = settings_.snapshot();
        std::lock_guard<std::mutex> lk(state_mtx_);
        state_.volume = std::clamp(s.volume, 0, 100);
        state_.is_signed_in = s.has_signed_in;
    }

    ui_thread_ = std::thread([this]() { ui_thread_main(); });
    return true;
}

void YtmEngine::stop() {
    if (!running_.exchange(false)) return;
    if (alive_token_) alive_token_->store(false);
    settings_.save();
    settings_.save_tiles();

    HWND ph = panel_hwnd_;
    if (ph && IsWindow(ph)) {
        PostMessageW(ph, WM_YTM_SHUTDOWN, 0, 0);
    } else {
        DWORD tid = ui_thread_id_.load();
        if (tid != 0) PostThreadMessageW(tid, WM_YTM_SHUTDOWN, 0, 0);
    }

    if (ui_thread_.joinable()) {
        ui_thread_.join();
    }
    {
        std::lock_guard<std::mutex> lk(pending_ui_mtx_);
        pending_ui_tasks_.clear();
    }
}

PlayerState YtmEngine::state_snapshot() const {
    std::lock_guard<std::mutex> lk(state_mtx_);
    return state_;
}

ReactionToast YtmEngine::reaction_toast() const {
    std::lock_guard<std::mutex> lk(state_mtx_);
    if (toast_.expire_tick_ms > GetTickCount64()) {
        return toast_;
    }
    return {};
}

void YtmEngine::set_toast(const std::string& text, int kind) {
    {
        std::lock_guard<std::mutex> lk(state_mtx_);
        toast_.text = text;
        toast_.kind = kind;
        toast_.expire_tick_ms = GetTickCount64() + 1850;
    }
    notify_ui();
}

void YtmEngine::notify_ui() {
    if (on_state_changed_) on_state_changed_();
    if (dock_pill_hwnd_ && IsWindowVisible(dock_pill_hwnd_)) {
        InvalidateRect(dock_pill_hwnd_, nullptr, FALSE);
    }
}

void YtmEngine::post_ui(std::function<void()> fn) {
    if (!running_.load()) return;
    HWND ph = panel_hwnd_;
    if (!ph || !IsWindow(ph)) {
        std::lock_guard<std::mutex> lk(pending_ui_mtx_);
        if (pending_ui_tasks_.size() < 64) {
            pending_ui_tasks_.push_back(std::move(fn));
        }
        return;
    }
    auto* heap_fn = new std::function<void()>(std::move(fn));
    if (!PostMessageW(ph, WM_YTM_EXEC, 0, reinterpret_cast<LPARAM>(heap_fn))) {
        delete heap_fn;
    }
}

void YtmEngine::toggle_play_pause() {
    {
        std::lock_guard<std::mutex> lk(state_mtx_);
        if (state_.has_active_track()) {
            state_.is_playing = !state_.is_playing;
            state_.status_text = state_.is_playing ? "Воспроизведение" : "На паузе";
            state_.state_revision++;
        }
    }
    notify_ui();
    post_ui([this]() { run_js("window.__overgridYtm && window.__overgridYtm.togglePlayPause();"); });
}

void YtmEngine::next_track() {
    post_ui([this]() { run_js("window.__overgridYtm && window.__overgridYtm.next();"); });
}

void YtmEngine::prev_track() {
    post_ui([this]() { run_js("window.__overgridYtm && window.__overgridYtm.prev();"); });
}

void YtmEngine::seek_to(double seconds) {
    double clamped = std::max(0.0, seconds);
    {
        std::lock_guard<std::mutex> lk(state_mtx_);
        if (state_.duration > 0.5) {
            clamped = std::min(clamped, std::max(0.0, state_.duration - 0.5));
        }
        state_.current_time = clamped;
        state_.state_revision++;
        lock_seek_until_ = GetTickCount64() + 950;
    }
    notify_ui();
    char buf[128];
    std::snprintf(buf, sizeof(buf), "window.__overgridYtm && window.__overgridYtm.seek(%.2f);", clamped);
    std::string js(buf);
    post_ui([this, js]() { run_js(js); });
}

void YtmEngine::set_volume(int vol) {
    int clamped = std::clamp(vol, 0, 100);
    uint64_t now = GetTickCount64();
    {
        std::lock_guard<std::mutex> lk(state_mtx_);
        state_.volume = clamped;
        if (clamped > 0) state_.is_muted = false;
        state_.state_revision++;
        lock_vol_until_ = now + 750;
        last_vol_send_tick_ = now;
    }
    settings_.set_volume(clamped);
    notify_ui();
    std::string js = "window.__overgridYtm && window.__overgridYtm.setVolume(" + std::to_string(clamped) + ");";
    post_ui([this, js]() { run_js(js); });
}

void YtmEngine::adjust_volume(int delta) {
    int cur = 80;
    {
        std::lock_guard<std::mutex> lk(state_mtx_);
        cur = state_.is_muted ? 0 : state_.volume;
    }
    set_volume(cur + delta);
}

void YtmEngine::toggle_mute() {
    {
        std::lock_guard<std::mutex> lk(state_mtx_);
        state_.is_muted = !state_.is_muted;
        state_.state_revision++;
        lock_vol_until_ = GetTickCount64() + 750;
    }
    notify_ui();
    post_ui([this]() { run_js("window.__overgridYtm && window.__overgridYtm.toggleMute();"); });
}

void YtmEngine::toggle_like() {
    LikeStatus next_status = LikeStatus::Like;
    {
        std::lock_guard<std::mutex> lk(state_mtx_);
        next_status = (state_.like_status == LikeStatus::Like) ? LikeStatus::Indifferent : LikeStatus::Like;
        state_.like_status = next_status;
        state_.state_revision++;
        lock_like_until_ = GetTickCount64() + 1300;
    }
    set_toast(next_status == LikeStatus::Like ? "Добавлено в понравившиеся" : "Лайк снят",
              next_status == LikeStatus::Like ? 1 : 0);
    post_ui([this]() { run_js("window.__overgridYtm && window.__overgridYtm.toggleLike();"); });
}

void YtmEngine::toggle_dislike() {
    LikeStatus next_status = LikeStatus::Dislike;
    {
        std::lock_guard<std::mutex> lk(state_mtx_);
        next_status = (state_.like_status == LikeStatus::Dislike) ? LikeStatus::Indifferent : LikeStatus::Dislike;
        state_.like_status = next_status;
        state_.state_revision++;
        lock_like_until_ = GetTickCount64() + 1300;
    }
    set_toast(next_status == LikeStatus::Dislike ? "Отмечено «Не нравится»" : "Дизлайк снят",
              next_status == LikeStatus::Dislike ? 2 : 0);
    post_ui([this]() { run_js("window.__overgridYtm && window.__overgridYtm.toggleDislike();"); });
}

void YtmEngine::toggle_shuffle() {
    {
        std::lock_guard<std::mutex> lk(state_mtx_);
        state_.is_shuffled = !state_.is_shuffled;
        state_.state_revision++;
    }
    notify_ui();
    post_ui([this]() { run_js("window.__overgridYtm && window.__overgridYtm.toggleShuffle();"); });
}

void YtmEngine::cycle_repeat() {
    {
        std::lock_guard<std::mutex> lk(state_mtx_);
        if (state_.repeat_mode == RepeatMode::None) state_.repeat_mode = RepeatMode::All;
        else if (state_.repeat_mode == RepeatMode::All) state_.repeat_mode = RepeatMode::One;
        else state_.repeat_mode = RepeatMode::None;
        state_.state_revision++;
    }
    notify_ui();
    post_ui([this]() { run_js("window.__overgridYtm && window.__overgridYtm.cycleRepeat();"); });
}

void YtmEngine::play_queue_index(int index) {
    std::string js = "window.__overgridYtm && window.__overgridYtm.playQueueIndex(" + std::to_string(index) + ");";
    post_ui([this, js]() { run_js(js); });
}

namespace {

struct ParsedYtMedia {
    bool ok = false;
    std::string video_id;
    std::string playlist_id;
    std::string error;
};

bool is_valid_yt_video_id(const std::string& s) {
    if (s.size() != 11) return false;
    for (unsigned char c : s) {
        if (!((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_' || c == '-')) {
            return false;
        }
    }
    return true;
}

std::string extract_query_param(const std::string& url, const std::string& key) {
    std::string needle1 = "?" + key + "=";
    std::string needle2 = "&" + key + "=";
    size_t pos = url.find(needle1);
    if (pos == std::string::npos) pos = url.find(needle2);
    if (pos == std::string::npos) return {};
    pos += needle1.size();
    size_t end = url.find_first_of("&# \t\r\n", pos);
    return (end == std::string::npos) ? url.substr(pos) : url.substr(pos, end - pos);
}

ParsedYtMedia parse_youtube_media_input(const std::string& raw) {
    ParsedYtMedia res;
    std::string s = trim_copy(raw);
    if (s.empty()) {
        res.error = "Введите ссылку на трек YouTube Music или видео YouTube";
        return res;
    }

    // Raw 11-char video ID
    if (s.find('/') == std::string::npos && s.find('?') == std::string::npos && is_valid_yt_video_id(s)) {
        res.ok = true;
        res.video_id = s;
        return res;
    }

    // Extract ?v=... and ?list=...
    std::string vid = extract_query_param(s, "v");
    std::string pid = extract_query_param(s, "list");

    // Handle youtu.be/<id>, /shorts/<id>, /live/<id>, /embed/<id>
    if (vid.empty()) {
        std::string low = to_lower_ascii(s);
        auto try_after = [&](const std::string& marker) {
            size_t p = low.find(marker);
            if (p == std::string::npos) return;
            p += marker.size();
            size_t e = s.find_first_of("?&#/ \t\r\n", p);
            std::string cand = (e == std::string::npos) ? s.substr(p) : s.substr(p, e - p);
            if (is_valid_yt_video_id(cand)) vid = cand;
        };
        try_after("youtu.be/");
        if (vid.empty()) try_after("/shorts/");
        if (vid.empty()) try_after("/live/");
        if (vid.empty()) try_after("/embed/");
    }

    if (!vid.empty() && !is_valid_yt_video_id(vid)) {
        vid.clear();
    }

    if (!vid.empty() || !pid.empty()) {
        res.ok = true;
        res.video_id = vid;
        res.playlist_id = pid;
        return res;
    }

    res.error = "Некорректная ссылка YouTube / YouTube Music";
    return res;
}

bool looks_like_youtube_url(const std::string& raw) {
    std::string low = to_lower_ascii(trim_copy(raw));
    return low.find("youtube.com/") != std::string::npos ||
           low.find("youtu.be/") != std::string::npos ||
           low.find("music.youtube.com") != std::string::npos;
}

} // namespace

void YtmEngine::remove_from_queue(int index) {
    if (index < 0) return;
    {
        std::lock_guard<std::mutex> lk(state_mtx_);
        if (index < static_cast<int>(state_.queue.size())) {
            state_.queue.erase(state_.queue.begin() + index);
            for (size_t i = 0; i < state_.queue.size(); ++i) {
                state_.queue[i].index = static_cast<int>(i);
            }
            state_.list_revision++;
            state_.state_revision++;
        }
    }
    notify_ui();
    std::string js = "window.__overgridYtm && window.__overgridYtm.removeQueueIndex(" + std::to_string(index) + ");";
    post_ui([this, js]() { run_js(js); });
}

void YtmEngine::add_track_to_queue_by_url(const std::string& raw_url_or_id, bool play_next) {
    auto parsed = parse_youtube_media_input(raw_url_or_id);
    if (!parsed.ok) {
        set_toast(parsed.error, 2);
        return;
    }
    if (!parsed.video_id.empty()) {
        std::string vid_json = json_dump(JsonValue(parsed.video_id));
        std::string js = "window.__overgridYtm && window.__overgridYtm.addVideoToQueue(" +
                         vid_json + ", " + (play_next ? "true" : "false") + ");";
        post_ui([this, js]() {
            if (wv_webview_) {
                run_js(js);
            } else {
                pending_scripts_.push_back(js);
            }
        });
    } else if (!parsed.playlist_id.empty()) {
        add_playlist_to_queue(parsed.playlist_id, play_next);
    }
}

void YtmEngine::add_input_to_queue(const std::string& raw_text, bool play_now) {
    std::string q = trim_copy(raw_text);
    if (q.empty()) return;

    auto parsed = parse_youtube_media_input(q);
    if (parsed.ok) {
        if (play_now) play_track_by_url(q);
        else add_track_to_queue_by_url(q, false);
        return;
    }

    // Plain text query -> search YouTube Music silently and queue/play the top matching track
    std::string q_json = json_dump(JsonValue(q));
    std::string js = "window.__overgridYtm && window.__overgridYtm.searchAndQueue(" +
                     q_json + ", " + (play_now ? "true" : "false") + ");";
    post_ui([this, js]() {
        if (wv_webview_) run_js(js);
        else pending_scripts_.push_back(js);
    });
}

void YtmEngine::play_track_by_url(const std::string& raw_url_or_id) {
    auto parsed = parse_youtube_media_input(raw_url_or_id);
    if (!parsed.ok) {
        set_toast(parsed.error, 2);
        return;
    }
    if (!parsed.video_id.empty()) {
        std::string vid_json = json_dump(JsonValue(parsed.video_id));
        std::string pid_json = json_dump(JsonValue(parsed.playlist_id));
        std::string watch_url = "https://music.youtube.com/watch?v=" + parsed.video_id +
                                (parsed.playlist_id.empty() ? "" : ("&list=" + parsed.playlist_id));
        std::string js = "if (window.__overgridYtm && window.__overgridYtm.playVideo) { "
                         "window.__overgridYtm.playVideo(" + vid_json + ", " + pid_json + "); } "
                         "else { location.href = " + json_dump(JsonValue(watch_url)) + "; }";
        post_ui([this, js, watch_url]() {
            if (wv_webview_) {
                run_js(js);
            } else {
                pending_scripts_.clear();
                pending_scripts_.push_back("window.__overgridYtm && window.__overgridYtm.armAutoPlay(false);");
                navigate_url(watch_url);
            }
        });
        set_toast("Запуск видео/трека в плеере", 1);
    } else if (!parsed.playlist_id.empty()) {
        open_playlist("https://music.youtube.com/playlist?list=" + parsed.playlist_id, false);
        set_toast("Запуск плейлиста", 1);
    }
}

void YtmEngine::add_playlist_to_queue(const std::string& playlist_id_or_url, bool play_next) {
    std::string pid = trim_copy(playlist_id_or_url);
    if (pid.find("list=") != std::string::npos) {
        pid = extract_query_param(pid, "list");
    }
    if (pid.rfind("VL", 0) == 0 && pid.size() > 2) pid = pid.substr(2);
    if (pid.empty()) {
        set_toast("Не удалось определить ID плейлиста", 2);
        return;
    }
    std::string pid_json = json_dump(JsonValue(pid));
    std::string js = "window.__overgridYtm && window.__overgridYtm.addPlaylistToQueue(" +
                     pid_json + ", " + (play_next ? "true" : "false") + ");";
    post_ui([this, js]() {
        if (wv_webview_) run_js(js);
        else pending_scripts_.push_back(js);
    });
}

void YtmEngine::add_search_result_to_queue(int index, bool play_next) {
    TrackItem item;
    {
        std::lock_guard<std::mutex> lk(state_mtx_);
        if (index >= 0 && index < static_cast<int>(state_.search_results.size())) {
            item = state_.search_results[index];
        } else {
            return;
        }
    }
    if (!item.video_id.empty()) {
        add_track_to_queue_by_url(item.video_id, play_next);
    } else if (!item.url.empty()) {
        if (item.item_type == "playlist" || item.url.find("list=") != std::string::npos) {
            add_playlist_to_queue(item.url, play_next);
        } else {
            add_track_to_queue_by_url(item.url, play_next);
        }
    }
}

void YtmEngine::browse_playlist_tracks(const std::string& playlist_id, const std::string& title) {
    if (playlist_id.empty()) return;
    {
        std::lock_guard<std::mutex> lk(state_mtx_);
        state_.browsing_playlist_id = playlist_id;
        state_.browsing_playlist_title = title.empty() ? "Плейлист" : title;
        state_.is_loading_playlist_tracks = true;
        state_.playlist_tracks.clear();
        state_.list_revision++;
        state_.state_revision++;
    }
    notify_ui();
    std::string pid_json = json_dump(JsonValue(playlist_id));
    std::string title_json = json_dump(JsonValue(title));
    std::string js = "window.__overgridYtm && window.__overgridYtm.fetchPlaylistTracks(" +
                     pid_json + ", " + title_json + ");";
    post_ui([this, js]() {
        if (wv_webview_) run_js(js);
        else pending_scripts_.push_back(js);
    });
}

void YtmEngine::close_playlist_browser() {
    {
        std::lock_guard<std::mutex> lk(state_mtx_);
        state_.browsing_playlist_id.clear();
        state_.browsing_playlist_title.clear();
        state_.is_loading_playlist_tracks = false;
        state_.playlist_tracks.clear();
        state_.list_revision++;
        state_.state_revision++;
    }
    notify_ui();
}

void YtmEngine::play_search_result(int index) {
    TrackItem item;
    {
        std::lock_guard<std::mutex> lk(state_mtx_);
        if (index >= 0 && index < static_cast<int>(state_.search_results.size())) {
            item = state_.search_results[index];
        } else {
            return;
        }
    }
    if (!item.url.empty()) {
        open_playlist(item.url, false);
    } else {
        std::string js = "window.__overgridYtm && window.__overgridYtm.playSearchIndex(" + std::to_string(index) + ");";
        post_ui([this, js]() { run_js(js); });
    }
}

void YtmEngine::open_playlist(const std::string& url, bool shuffle) {
    if (url.empty()) return;
    settings_.set_last_playlist_url(url);
    post_ui([this, url, shuffle]() {
        std::string js = std::string("window.__overgridYtm && window.__overgridYtm.armAutoPlay(") +
                         (shuffle ? "true" : "false") + ");";
        pending_scripts_.clear();
        pending_scripts_.push_back(js);
        navigate_url(url);
    });
}

void YtmEngine::search_query(const std::string& query) {
    std::string q = trim_copy(query);
    if (q.empty()) return;

    // If the user pasted a direct YouTube / YouTube Music link into search, play it directly!
    if (looks_like_youtube_url(q)) {
        auto parsed = parse_youtube_media_input(q);
        if (parsed.ok) {
            play_track_by_url(q);
            return;
        }
    }

    settings_.reset_all_search_scrolls();
    {
        std::lock_guard<std::mutex> lk(state_mtx_);
        state_.is_searching = true;
        state_.last_search_query = q;
        state_.state_revision++;
    }
    notify_ui();
    std::string q_json = json_dump(JsonValue(q));
    std::string fallback_url = "https://music.youtube.com/search?q=" + url_encode(q);
    std::string js = "if (window.__overgridYtm && window.__overgridYtm.search) { window.__overgridYtm.search(" +
                     q_json + "); } else { location.href = " + json_dump(JsonValue(fallback_url)) + "; }";
    post_ui([this, js]() {
        if (wv_webview_) {
            run_js(js);
        } else {
            pending_scripts_.push_back(js);
        }
    });
}

void YtmEngine::refresh_playlists() {
    post_ui([this]() { run_js("window.__overgridYtm && window.__overgridYtm.refreshLists();"); });
}

bool YtmEngine::is_our_child_window(HWND h) const {
    if (!h) return false;
    if (h == panel_hwnd_ || h == dropdown_hwnd_ || h == add_pl_hwnd_ ||
        h == add_track_hwnd_ || h == search_hwnd_ || h == inline_search_hwnd_ ||
        h == drop_target_hwnd_ || h == dock_pill_hwnd_) return true;
    if (IsChild(panel_hwnd_, h)) return true;
    for (const auto* p : ext_popups_) {
        if (p && p->hwnd && (p->hwnd == h || IsChild(p->hwnd, h))) return true;
    }
    if (GetWindow(h, GW_OWNER) == panel_hwnd_) return true;
    wchar_t cls[64]{};
    if (GetClassNameW(h, cls, 64) > 0) {
        if (wcsncmp(cls, L"Chrome_", 7) == 0 || wcscmp(cls, L"Intermediate D3D Window") == 0) {
            return true;
        }
    }
    return false;
}

void YtmEngine::ensure_topmost_above_overlay() {
    if (!panel_hwnd_ || !IsWindowVisible(panel_hwnd_)) return;

    bool covered_by_host = false;
    DWORD my_pid = GetCurrentProcessId();
    for (HWND w = GetWindow(panel_hwnd_, GW_HWNDPREV); w != nullptr; w = GetWindow(w, GW_HWNDPREV)) {
        if (!IsWindowVisible(w)) continue;
        if (is_our_child_window(w)) continue;
        DWORD wpid = 0;
        GetWindowThreadProcessId(w, &wpid);
        if (wpid == my_pid) {
            covered_by_host = true;
            break;
        }
    }

    if (covered_by_host) {
        SetWindowPos(panel_hwnd_, HWND_TOPMOST, 0, 0, 0, 0,
                     SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
    }

    if (dropdown_hwnd_ && IsWindowVisible(dropdown_hwnd_)) {
        SetWindowPos(dropdown_hwnd_, HWND_TOPMOST, 0, 0, 0, 0,
                     SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
    }
    for (auto* p : ext_popups_) {
        if (p && p->hwnd && IsWindowVisible(p->hwnd)) {
            SetWindowPos(p->hwnd, HWND_TOPMOST, 0, 0, 0, 0,
                         SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
        }
    }
}

int YtmEngine::panel_web_top() const {
    if (!tools_bar_open_) return 56;
    return ext_drawer_open_ ? 344 : 104;
}

void YtmEngine::sync_webview_bounds_and_visibility() {
    if (!wv_controller_ || !panel_hwnd_) return;
    RECT rc{};
    GetClientRect(panel_hwnd_, &rc);
    int web_top = panel_web_top();
    RECT bounds{0, web_top, rc.right, rc.bottom};
    wv_controller_->put_Bounds(bounds);
    wv_controller_->put_IsVisible(IsWindowVisible(panel_hwnd_) ? TRUE : FALSE);
    wv_controller_->NotifyParentWindowPositionChanged();
}

HWND YtmEngine::find_host_window_by_class(const wchar_t* cls_name) const {
    if (!cls_name) return nullptr;
    DWORD my_pid = GetCurrentProcessId();
    HWND cur = nullptr;
    while ((cur = FindWindowExW(nullptr, cur, cls_name, nullptr)) != nullptr) {
        DWORD pid = 0;
        GetWindowThreadProcessId(cur, &pid);
        if (pid == my_pid) return cur;
    }
    return nullptr;
}

HWND YtmEngine::find_host_topmost_owner() const {
    const wchar_t* candidates[] = {
        L"OvergridNativeTileChrome",
        L"OvergridNativeDockBar",
        L"OvergridNativeOverlay"
    };
    for (const wchar_t* cls : candidates) {
        HWND h = find_host_window_by_class(cls);
        if (h && IsWindowVisible(h)) return h;
    }
    for (const wchar_t* cls : candidates) {
        HWND h = find_host_window_by_class(cls);
        if (h) return h;
    }
    return nullptr;
}

void YtmEngine::force_foreground_topmost(HWND hwnd) {
    if (!hwnd || !IsWindow(hwnd)) return;
    HWND fg = GetForegroundWindow();
    DWORD fg_tid = fg ? GetWindowThreadProcessId(fg, nullptr) : 0;
    DWORD my_tid = GetCurrentThreadId();
    bool attached = (fg_tid != 0 && fg_tid != my_tid) && (AttachThreadInput(fg_tid, my_tid, TRUE) != 0);

    SetWindowPos(hwnd, HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_SHOWWINDOW);
    BringWindowToTop(hwnd);
    SetForegroundWindow(hwnd);
    SetActiveWindow(hwnd);

    if (attached) {
        AttachThreadInput(fg_tid, my_tid, FALSE);
    }
}

void YtmEngine::show_panel(bool navigate_sign_in) {
    post_ui([this, navigate_sign_in]() {
        if (!panel_hwnd_) return;
        RECT wa{};
        SystemParametersInfoW(SPI_GETWORKAREA, 0, &wa, 0);
        int sw = wa.right - wa.left;
        int sh = wa.bottom - wa.top;
        int pw = std::clamp(static_cast<int>(sw * 0.78), 800, 1100);
        int ph = std::clamp(static_cast<int>(sh * 0.78), 520, 740);
        int px = wa.left + (sw - pw) / 2;
        int py = wa.top + (sh - ph) / 2;

        HWND owner = find_host_topmost_owner();
        if (owner) {
            SetWindowLongPtrW(panel_hwnd_, GWLP_HWNDPARENT, reinterpret_cast<LONG_PTR>(owner));
        }

        panel_open_tick_ = GetTickCount64();
        SetWindowPos(panel_hwnd_, HWND_TOPMOST, px, py, pw, ph, SWP_SHOWWINDOW);
        ShowWindow(panel_hwnd_, SW_SHOW);
        force_foreground_topmost(panel_hwnd_);
        SetTimer(panel_hwnd_, TIMER_ZORDER_GUARD, 160, nullptr);
        layout_panel();
        sync_webview_bounds_and_visibility();

        if (!wv_webview_ && !wv_initializing_) {
            init_webview2(settings_.snapshot().extensions_enabled);
        }

        if (navigate_sign_in) {
            const std::string login_url =
                "https://accounts.google.com/ServiceLogin?service=youtube&continue=https%3A%2F%2Fmusic.youtube.com%2F";
            if (wv_webview_) navigate_url(login_url);
            else pending_navigate_signin_ = true;
        }
    });
}

void YtmEngine::hide_panel() {
    post_ui([this]() {
        close_dropdown();
        close_all_extension_popups();
        if (panel_hwnd_) {
            KillTimer(panel_hwnd_, TIMER_ZORDER_GUARD);
            SetWindowLongPtrW(panel_hwnd_, GWLP_HWNDPARENT, 0);
            if (IsWindowVisible(panel_hwnd_)) {
                ShowWindow(panel_hwnd_, SW_HIDE);
            }
        }
        if (wv_controller_) {
            wv_controller_->put_IsVisible(FALSE);
        }
    });
}

void YtmEngine::on_overlay_visibility_changed(bool overlay_open) {
    overlay_open_atomic_.store(overlay_open);
    post_ui([this, overlay_open]() {
        overlay_open_ = overlay_open;
        if (!overlay_open) {
            close_inline_search();
            close_dropdown();
            close_all_extension_popups();
            if (panel_hwnd_) {
                KillTimer(panel_hwnd_, TIMER_ZORDER_GUARD);
                if (IsWindowVisible(panel_hwnd_)) ShowWindow(panel_hwnd_, SW_HIDE);
            }
            if (wv_controller_) wv_controller_->put_IsVisible(FALSE);
        }
        update_dock_pill_layout_and_visibility();
    });
}

void YtmEngine::on_dockbar_visibility_changed(bool visible, int edge) {
    post_ui([this, visible, edge]() {
        dock_visible_ = visible;
        dock_edge_ = edge;
        update_dock_pill_layout_and_visibility();
    });
}

void YtmEngine::show_add_playlist_dialog() {
    post_ui([this]() { create_add_playlist_dialog(); });
}

void YtmEngine::show_add_track_dialog() {
    post_ui([this]() { create_add_track_dialog(); });
}

void YtmEngine::show_search_dialog() {
    post_ui([this]() { create_search_dialog(); });
}

void YtmEngine::show_inline_search(int screen_x, int screen_y, int w, int h) {
    post_ui([this, screen_x, screen_y, w, h]() { create_inline_input_box(0, screen_x, screen_y, w, h); });
}

void YtmEngine::show_inline_queue_input(int screen_x, int screen_y, int w, int h) {
    post_ui([this, screen_x, screen_y, w, h]() { create_inline_input_box(1, screen_x, screen_y, w, h); });
}

void YtmEngine::close_inline_search() {
    post_ui([this]() { destroy_inline_input_box(); });
}

void YtmEngine::update_queue_drop_zone(float tile_w, float tile_h, float field_x, float field_y, float field_w, float field_h) {
    uint64_t now = GetTickCount64();
    {
        std::lock_guard<std::mutex> lk(drop_zone_mtx_);
        drop_zone_.tile_w = tile_w;
        drop_zone_.tile_h = tile_h;
        drop_zone_.fx = field_x;
        drop_zone_.fy = field_y;
        drop_zone_.fw = field_w;
        drop_zone_.fh = field_h;
        drop_zone_.last_seen_tick = now;
    }
    drop_zone_last_tick_atomic_.store(now);
}

void YtmEngine::clear_queue_drop_zone() {
    {
        std::lock_guard<std::mutex> lk(drop_zone_mtx_);
        drop_zone_.last_seen_tick = 0;
        drop_zone_.fw = 0;
        drop_zone_.fh = 0;
    }
    drop_zone_last_tick_atomic_.store(0);
    if (drop_zone_hovered_.exchange(false)) {
        notify_ui();
    }
}

bool YtmEngine::is_queue_drop_hovered() const {
    return drop_zone_hovered_.load();
}

void YtmEngine::set_drop_hovered(bool v) {
    if (drop_zone_hovered_.exchange(v) != v) {
        notify_ui();
    }
}

void YtmEngine::set_wheel_callbacks(std::function<bool()> is_list_hovered, std::function<bool(int)> on_wheel) {
    is_list_hovered_fn_ = std::move(is_list_hovered);
    on_wheel_fn_ = std::move(on_wheel);
}

LRESULT CALLBACK YtmEngine::low_level_mouse_proc(int nCode, WPARAM wp, LPARAM lp) {
    if (nCode == HC_ACTION) {
        YtmEngine* eng = g_wheel_hook_engine.load();
        if (eng && eng->running_.load()) {
            const auto* ms = reinterpret_cast<const MSLLHOOKSTRUCT*>(lp);
            if (wp == WM_MOUSEWHEEL && eng->overlay_open_atomic_.load() &&
                eng->is_list_hovered_fn_ && eng->is_list_hovered_fn_()) {
                HWND hUnder = WindowFromPoint(ms->pt);
                DWORD pid = 0;
                if (hUnder) GetWindowThreadProcessId(hUnder, &pid);
                if (pid == GetCurrentProcessId() &&
                    !(eng->panel_hwnd_ && IsWindowVisible(eng->panel_hwnd_) &&
                      (hUnder == eng->panel_hwnd_ || IsChild(eng->panel_hwnd_, hUnder)))) {
                    short delta = static_cast<short>(HIWORD(ms->mouseData));
                    if (delta != 0 && eng->panel_hwnd_) {
                        PostMessageW(eng->panel_hwnd_, WM_YTM_WHEEL, static_cast<WPARAM>(delta), 0);
                        return 1;
                    }
                }
            } else if (wp == WM_LBUTTONDOWN) {
                HWND hUnder = WindowFromPoint(ms->pt);
                DWORD pid = 0;
                if (hUnder) GetWindowThreadProcessId(hUnder, &pid);
                // Track drags initiated outside Overgrid (e.g. from Zen/Chrome/Edge/Firefox)
                eng->external_drag_active_.store(pid != 0 && pid != GetCurrentProcessId());
            } else if (wp == WM_LBUTTONUP) {
                bool was_drag = eng->external_drag_active_.exchange(false);
                if ((was_drag || eng->drop_target_visible_.load()) && eng->panel_hwnd_) {
                    PostMessageW(eng->panel_hwnd_, WM_YTM_DROP_SYNC, 0, 0);
                }
            } else if (wp == WM_MOUSEMOVE && eng->external_drag_active_.load()) {
                uint64_t now = GetTickCount64();
                uint64_t seen = eng->drop_zone_last_tick_atomic_.load();
                if (seen != 0 && (now - seen) < 3500 && eng->panel_hwnd_) {
                    uint64_t prev = eng->last_drag_post_tick_.load();
                    if ((now - prev) >= 25) {
                        eng->last_drag_post_tick_.store(now);
                        PostMessageW(eng->panel_hwnd_, WM_YTM_DROP_SYNC, 1,
                                     MAKELPARAM(static_cast<short>(ms->pt.x), static_cast<short>(ms->pt.y)));
                    }
                }
            }
        }
    }
    return CallNextHookEx(nullptr, nCode, wp, lp);
}

void YtmEngine::shutdown_on_ui_thread() {
    g_wheel_hook_engine.store(nullptr);
    if (mouse_hook_) {
        UnhookWindowsHookEx(mouse_hook_);
        mouse_hook_ = nullptr;
    }
    close_dropdown();
    close_all_extension_popups();
    destroy_inline_input_box();
    if (drop_target_hwnd_) {
        RevokeDragDrop(drop_target_hwnd_);
        DestroyWindow(drop_target_hwnd_);
        drop_target_hwnd_ = nullptr;
    }
    if (zone_drop_target_) {
        zone_drop_target_->Release();
        zone_drop_target_ = nullptr;
    }
    if (dock_pill_hwnd_)     {
        KillTimer(dock_pill_hwnd_, TIMER_DOCK_SYNC);
        SetWindowLongPtrW(dock_pill_hwnd_, GWLP_HWNDPARENT, 0);
        DestroyWindow(dock_pill_hwnd_);
        dock_pill_hwnd_ = nullptr;
    }
    if (add_pl_hwnd_)        { DestroyWindow(add_pl_hwnd_); add_pl_hwnd_ = nullptr; }
    if (add_track_hwnd_)     { DestroyWindow(add_track_hwnd_); add_track_hwnd_ = nullptr; }
    if (search_hwnd_)        { DestroyWindow(search_hwnd_); search_hwnd_ = nullptr; }

    if (wv_controller_) {
        wv_controller_->Close();
        wv_controller_->Release();
        wv_controller_ = nullptr;
    }
    if (wv_webview_) { wv_webview_->Release(); wv_webview_ = nullptr; }
    if (wv_env_)     { wv_env_->Release(); wv_env_ = nullptr; }

    if (panel_hwnd_) {
        KillTimer(panel_hwnd_, TIMER_ZORDER_GUARD);
        SetWindowLongPtrW(panel_hwnd_, GWLP_HWNDPARENT, 0);
        DestroyWindow(panel_hwnd_);
        panel_hwnd_ = nullptr;
    }

    MSG pm{};
    uint64_t t0 = GetTickCount64();
    while (GetTickCount64() - t0 < 120) {
        while (PeekMessageW(&pm, nullptr, 0, 0, PM_REMOVE)) {
            if (pm.message == WM_QUIT) break;
            TranslateMessage(&pm);
            DispatchMessageW(&pm);
        }
        Sleep(10);
    }
    PostQuitMessage(0);
}

void YtmEngine::ui_thread_main() {
    for (int i = 0; i < 8 && running_.load(); ++i) Sleep(10);
    if (!running_.load()) return;

    HRESULT ole_hr = OleInitialize(nullptr);
    ui_thread_id_.store(GetCurrentThreadId());

    MSG dummy{};
    PeekMessageW(&dummy, nullptr, WM_USER, WM_USER, PM_NOREMOVE);

    Gdiplus::GdiplusStartupInput gdip_in;
    Gdiplus::GdiplusStartup(&gdip_token_, &gdip_in, nullptr);

    INITCOMMONCONTROLSEX icc{sizeof(icc), ICC_STANDARD_CLASSES};
    InitCommonControlsEx(&icc);

    font_ui_ = CreateFontW(-14, 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE, DEFAULT_CHARSET,
                           OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY,
                           DEFAULT_PITCH | FF_SWISS, L"Segoe UI");
    brush_bg_ = CreateSolidBrush(RGB(20, 20, 24));
    brush_card_ = CreateSolidBrush(RGB(27, 27, 33));

    if (running_.load()) {
        create_panel_window();
        create_drop_target_window();
        g_wheel_hook_engine.store(this);
        mouse_hook_ = SetWindowsHookExW(WH_MOUSE_LL, low_level_mouse_proc, dll_hinstance(), 0);
        rescan_browsers_and_extensions();

        std::vector<std::function<void()>> early;
        {
            std::lock_guard<std::mutex> lk(pending_ui_mtx_);
            early.swap(pending_ui_tasks_);
        }
        for (auto& fn : early) {
            if (running_.load() && fn) fn();
        }

        if (running_.load()) {
            auto s = settings_.snapshot();
            init_webview2(s.extensions_enabled);
        }
    }

    if (!running_.load()) {
        shutdown_on_ui_thread();
    }

    MSG msg{};
    while (GetMessageW(&msg, nullptr, 0, 0) > 0) {
        if (msg.message == WM_YTM_SHUTDOWN) {
            shutdown_on_ui_thread();
            continue;
        }
        if (add_pl_hwnd_ && IsDialogMessageW(add_pl_hwnd_, &msg)) continue;
        if (search_hwnd_ && IsDialogMessageW(search_hwnd_, &msg)) continue;
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }

    g_wheel_hook_engine.store(nullptr);
    if (mouse_hook_) { UnhookWindowsHookEx(mouse_hook_); mouse_hook_ = nullptr; }
    if (panel_hwnd_ || dock_pill_hwnd_ || wv_controller_) {
        close_dropdown();
        close_all_extension_popups();
        if (inline_search_hwnd_) { DestroyWindow(inline_search_hwnd_); inline_search_hwnd_ = nullptr; inline_search_edit_ = nullptr; }
        if (dock_pill_hwnd_)     { DestroyWindow(dock_pill_hwnd_); dock_pill_hwnd_ = nullptr; }
        if (add_pl_hwnd_)        { DestroyWindow(add_pl_hwnd_); add_pl_hwnd_ = nullptr; }
        if (search_hwnd_)        { DestroyWindow(search_hwnd_); search_hwnd_ = nullptr; }
        if (wv_controller_)      { wv_controller_->Close(); wv_controller_->Release(); wv_controller_ = nullptr; }
        if (wv_webview_)         { wv_webview_->Release(); wv_webview_ = nullptr; }
        if (wv_env_)             { wv_env_->Release(); wv_env_ = nullptr; }
        if (panel_hwnd_)         { DestroyWindow(panel_hwnd_); panel_hwnd_ = nullptr; }
    }

    unregister_all_classes();

    if (font_ui_)    { DeleteObject(font_ui_); font_ui_ = nullptr; }
    if (brush_bg_)   { DeleteObject(brush_bg_); brush_bg_ = nullptr; }
    if (brush_card_) { DeleteObject(brush_card_); brush_card_ = nullptr; }

    if (gdip_token_) { Gdiplus::GdiplusShutdown(gdip_token_); gdip_token_ = 0; }
    if (SUCCEEDED(ole_hr)) OleUninitialize();
    ui_thread_id_.store(0);
}

void YtmEngine::create_panel_window() {
    HINSTANCE hinst = dll_hinstance();
    UnregisterClassW(kClsPanel, hinst);
    WNDCLASSEXW wc{};
    wc.cbSize = sizeof(wc);
    wc.style = CS_HREDRAW | CS_VREDRAW;
    wc.lpfnWndProc = panel_wnd_proc;
    wc.hInstance = hinst;
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wc.hbrBackground = brush_bg_;
    wc.lpszClassName = kClsPanel;
    RegisterClassExW(&wc);

    panel_hwnd_ = CreateWindowExW(
        WS_EX_TOOLWINDOW | WS_EX_TOPMOST,
        kClsPanel,
        L"YouTube Music",
        WS_POPUP | WS_CLIPCHILDREN,
        100, 100, 1040, 680,
        nullptr, nullptr, hinst, this);

    if (panel_hwnd_) {
        apply_dark_window_style(panel_hwnd_, true);
        layout_panel();
    }
}

void YtmEngine::layout_panel() {
    if (!panel_hwnd_) return;
    RECT rc{};
    GetClientRect(panel_hwnd_, &rc);
    int w = rc.right - rc.left;

    panel_buttons_.clear();
    hovered_btn_idx_ = -1;
    pressed_btn_idx_ = -1;

    auto snap = settings_.snapshot();

    panel_buttons_.push_back({ID_BTN_BACK,   0, {58, 13, 90, 43},  "←", false, false, false, false, false, true, true});
    panel_buttons_.push_back({ID_BTN_RELOAD, 0, {92, 13, 124, 43}, "⟳", false, false, false, false, false, true, true});
    panel_buttons_.push_back({ID_BTN_HOME,   0, {126, 13, 158, 43}, "⌂", false, false, false, false, false, true, true});

    int en_cnt = 0;
    for (const auto& e : all_extensions_) if (e.is_enabled) ++en_cnt;
    std::string tools_lbl = (snap.extensions_enabled && en_cnt > 0)
        ? ("⚙ Панель · " + std::to_string(en_cnt) + (tools_bar_open_ ? " ▴" : " ▾"))
        : ("⚙ Панель " + std::string(tools_bar_open_ ? "▴" : "▾"));

    panel_buttons_.push_back({ID_BTN_TOGGLE_TOOLS, 0, {w - 314, 13, w - 196, 43}, tools_lbl, tools_bar_open_, false, false, false, false, true, false});
    panel_buttons_.push_back({ID_BTN_SIGNIN, 0, {w - 188, 13, w - 54, 43}, "Войти в Google", true, false, false, false, false, true, false});
    panel_buttons_.push_back({ID_BTN_CLOSE,  0, {w - 44, 13, w - 14, 43}, "✕", false, true, false, false, false, true, false});

    if (tools_bar_open_) {
        std::string cur_browser_lbl = "Браузер по умолчанию";
        if (const BrowserInfo* sel = selected_browser_info()) {
            cur_browser_lbl = sel->name;
            if (sel->is_default) cur_browser_lbl += " · По умолч.";
            else if (sel->is_chromium) cur_browser_lbl += " (" + std::to_string(sel->extension_count) + ")";
        }

        panel_buttons_.push_back({ID_BTN_BROWSER_DROP, 0, {88, 64, 344, 94}, cur_browser_lbl, false, false, false, false, true, true, false});
        panel_buttons_.push_back({ID_BTN_RESCAN,       0, {352, 64, 384, 94}, "⟳", false, false, false, false, false, true, false});

        int badge_n = en_cnt > 0 ? en_cnt : static_cast<int>(all_extensions_.size());
        std::string ext_lbl = "Расширения (" + std::to_string(badge_n) + ") " + (ext_drawer_open_ ? "▴" : "▾");

        panel_buttons_.push_back({ID_CHK_EXT_ENABLED, 0, {w - 318, 64, w - 166, 94}, "Расширения", false, false, true, snap.extensions_enabled, false, true, false});
        panel_buttons_.push_back({ID_BTN_EXT_DRAWER,  0, {w - 158, 64, w - 14, 94}, ext_lbl, ext_drawer_open_, false, false, false, false, true, false});
    }

    if (tools_bar_open_ && ext_drawer_open_) {
        int dy = 114;
        std::string flt_lbl = "Все браузеры";
        for (const auto& b : browsers_) {
            if (b.is_chromium && b.id == ext_filter_browser_id_) {
                flt_lbl = b.name + " (" + std::to_string(b.extension_count) + ")";
                break;
            }
        }
        panel_buttons_.push_back({ID_BTN_EXT_FILTER_DROP,  0, {186, dy - 1, 396, dy + 27}, flt_lbl, false, false, false, false, true, true, false});
        panel_buttons_.push_back({ID_BTN_EXT_ADD_FOLDER,   0, {w - 282, dy - 1, w - 156, dy + 27}, "+ Добавить папку", false, false, false, false, false, true, false});
        panel_buttons_.push_back({ID_BTN_EXT_APPLY,        0, {w - 148, dy - 1, w - 50, dy + 27},  "Применить", true, false, false, false, false, true, false});
        panel_buttons_.push_back({ID_BTN_EXT_CLOSE_DRAWER, 0, {w - 42, dy - 1, w - 14, dy + 27},   "✕", false, true, false, false, false, true, false});

        int list_y = 168;
        int row_h = 38;
        int row_gap = 4;
        int max_vis = 4;
        int total = static_cast<int>(filtered_ext_indices_.size());
        ext_scroll_offset_ = std::clamp(ext_scroll_offset_, 0, std::max(0, total - max_vis));

        bool has_scroll = (total > max_vis);
        int card_right = has_scroll ? (w - 42) : (w - 14);

        if (has_scroll) {
            panel_buttons_.push_back({ID_BTN_EXT_SCROLL_UP, 0, {w - 36, list_y, w - 14, list_y + 24}, "▲", false, false, false, false, false, ext_scroll_offset_ > 0, false});
            panel_buttons_.push_back({ID_BTN_EXT_SCROLL_DN, 0, {w - 36, list_y + max_vis * (row_h + row_gap) - 28, w - 14, list_y + max_vis * (row_h + row_gap) - 4}, "▼", false, false, false, false, false, ext_scroll_offset_ + max_vis < total, false});
        }

        for (int i = 0; i < max_vis && (ext_scroll_offset_ + i) < total; ++i) {
            int all_idx = filtered_ext_indices_[ext_scroll_offset_ + i];
            const auto& ext = all_extensions_[all_idx];
            int ry = list_y + i * (row_h + row_gap);

            panel_buttons_.push_back({ID_BTN_EXT_ROW_TOGGLE, all_idx, {22, ry + 7, 64, ry + 31}, "", false, false, true, ext.is_enabled, false, true, false});

            int rx = card_right - 8;
            if (ext.is_custom) {
                panel_buttons_.push_back({ID_BTN_EXT_ROW_REMOVE, all_idx, {rx - 68, ry + 6, rx, ry + 32}, "Удалить", false, true, false, false, false, true, false});
                rx -= 74;
            }
            if (ext.is_enabled && ext.is_loaded && ext.has_ui_page()) {
                panel_buttons_.push_back({ID_BTN_EXT_ROW_OPEN, all_idx, {rx - 86, ry + 6, rx, ry + 32}, "Открыть UI", true, false, false, false, false, true, false});
            }
        }
    }

    sync_webview_bounds_and_visibility();
    InvalidateRect(panel_hwnd_, nullptr, FALSE);
}

void YtmEngine::paint_panel(HDC hdc, int w, int h) {
    HDC memdc = CreateCompatibleDC(hdc);
    HBITMAP bmp = CreateCompatibleBitmap(hdc, w, h);
    HGDIOBJ oldbmp = SelectObject(memdc, bmp);

    {
        Gdiplus::Graphics g(memdc);
        g.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);
        g.SetTextRenderingHint(Gdiplus::TextRenderingHintClearTypeGridFit);

        Gdiplus::SolidBrush br_bg(Gdiplus::Color(255, 20, 20, 24));
        g.FillRectangle(&br_bg, 0, 0, w, h);

        Gdiplus::LinearGradientBrush br_hdr(
            Gdiplus::Point(0, 0), Gdiplus::Point(0, 56),
            Gdiplus::Color(255, 29, 29, 36), Gdiplus::Color(255, 22, 22, 27));
        g.FillRectangle(&br_hdr, 0, 0, w, 56);

        Gdiplus::Pen pen_top(Gdiplus::Color(26, 255, 255, 255), 1.0f);
        g.DrawLine(&pen_top, 0, 0, w, 0);

        Gdiplus::Pen pen_div(Gdiplus::Color(22, 255, 255, 255), 1.0f);
        int web_top = panel_web_top();
        if (tools_bar_open_) {
            Gdiplus::SolidBrush br_bar(Gdiplus::Color(255, 24, 24, 30));
            g.FillRectangle(&br_bar, 0, 56, w, 48);
            g.DrawLine(&pen_div, 0, 56, w, 56);
            g.DrawLine(&pen_div, 0, 103, w, 103);

            if (ext_drawer_open_) {
                Gdiplus::SolidBrush br_dr(Gdiplus::Color(255, 21, 21, 27));
                g.FillRectangle(&br_dr, 0, 104, w, 240);
                g.DrawLine(&pen_div, 0, 343, w, 343);
            }
        } else {
            g.DrawLine(&pen_div, 0, 55, w, 55);
        }

        Gdiplus::FontFamily fam(L"Segoe UI");
        Gdiplus::Font f_title(&fam, 14.5f, Gdiplus::FontStyleBold, Gdiplus::UnitPixel);
        Gdiplus::Font f_ui(&fam, 13.0f, Gdiplus::FontStyleRegular, Gdiplus::UnitPixel);
        Gdiplus::Font f_btn(&fam, 12.5f, Gdiplus::FontStyleBold, Gdiplus::UnitPixel);
        Gdiplus::Font f_small(&fam, 11.5f, Gdiplus::FontStyleRegular, Gdiplus::UnitPixel);

        Gdiplus::StringFormat sf_center;
        sf_center.SetAlignment(Gdiplus::StringAlignmentCenter);
        sf_center.SetLineAlignment(Gdiplus::StringAlignmentCenter);
        sf_center.SetTrimming(Gdiplus::StringTrimmingEllipsisCharacter);
        sf_center.SetFormatFlags(Gdiplus::StringFormatFlagsNoWrap);

        Gdiplus::StringFormat sf_left;
        sf_left.SetAlignment(Gdiplus::StringAlignmentNear);
        sf_left.SetLineAlignment(Gdiplus::StringAlignmentCenter);
        sf_left.SetTrimming(Gdiplus::StringTrimmingEllipsisCharacter);
        sf_left.SetFormatFlags(Gdiplus::StringFormatFlagsNoWrap);

        Gdiplus::RectF badge_rc(14.0f, 11.0f, 34.0f, 34.0f);
        Gdiplus::LinearGradientBrush br_badge(
            Gdiplus::PointF(14.0f, 11.0f), Gdiplus::PointF(48.0f, 45.0f),
            Gdiplus::Color(255, 255, 51, 88), Gdiplus::Color(255, 224, 27, 68));
        g.FillEllipse(&br_badge, badge_rc);
        Gdiplus::Pen pen_ring(Gdiplus::Color(225, 255, 255, 255), 1.5f);
        g.DrawEllipse(&pen_ring, 20.0f, 17.0f, 22.0f, 22.0f);
        Gdiplus::SolidBrush br_white(Gdiplus::Color(255, 255, 255, 255));
        Gdiplus::PointF tri[3] = { {28.5f, 22.5f}, {37.0f, 28.0f}, {28.5f, 33.5f} };
        g.FillPolygon(&br_white, tri, 3);

        Gdiplus::RectF nav_bg(55.0f, 11.0f, 106.0f, 34.0f);
        Gdiplus::SolidBrush br_nav(Gdiplus::Color(255, 34, 34, 42));
        fill_round_rect(g, nav_bg, 10.0f, br_nav);
        Gdiplus::Pen pen_nav(Gdiplus::Color(24, 255, 255, 255), 1.0f);
        stroke_round_rect(g, nav_bg, 10.0f, pen_nav);

        float hdr_txt_w = std::max(120.0f, static_cast<float>(w - 496));
        Gdiplus::RectF title_rc(172.0f, 8.0f, hdr_txt_w, 20.0f);
        Gdiplus::SolidBrush br_txt(Gdiplus::Color(255, 242, 244, 250));
        g.DrawString(L"YouTube Music", -1, &f_title, title_rc, &sf_center, &br_txt);

        Gdiplus::RectF hint_rc(172.0f, 28.0f, hdr_txt_w, 18.0f);
        Gdiplus::SolidBrush br_muted(Gdiplus::Color(255, 138, 145, 168));
        if (!tools_bar_open_ && !panel_feedback_.empty()) {
            Gdiplus::SolidBrush br_fb(panel_feedback_is_err_
                ? Gdiplus::Color(255, 245, 105, 112)
                : Gdiplus::Color(255, 76, 217, 132));
            std::wstring wf = utf8_to_wide(panel_feedback_);
            g.DrawString(wf.c_str(), -1, &f_small, hint_rc, &sf_center, &br_fb);
        } else {
            std::string hint_str = "Esc или клик вне окна — скрыть  ·  музыка продолжит играть";
            if (const BrowserInfo* sel = selected_browser_info()) {
                hint_str = sel->name + " (WebView2)  ·  Esc или клик вне окна — скрыть";
            }
            std::wstring wh = utf8_to_wide(hint_str);
            g.DrawString(wh.c_str(), -1, &f_small, hint_rc, &sf_center, &br_muted);
        }

        Gdiplus::SolidBrush br_sec(Gdiplus::Color(255, 185, 192, 212));
        if (tools_bar_open_) {
            Gdiplus::RectF br_lbl(14.0f, 64.0f, 70.0f, 30.0f);
            g.DrawString(L"Браузер:", -1, &f_ui, br_lbl, &sf_left, &br_sec);

            if (!panel_feedback_.empty()) {
                Gdiplus::RectF fb_rc(394.0f, 66.0f, std::max(60.0f, static_cast<float>(w - 724)), 26.0f);
                Gdiplus::SolidBrush br_fb(panel_feedback_is_err_
                    ? Gdiplus::Color(255, 245, 105, 112)
                    : Gdiplus::Color(255, 76, 217, 132));
                std::wstring wf = utf8_to_wide(panel_feedback_);
                g.DrawString(wf.c_str(), -1, &f_small, fb_rc, &sf_left, &br_fb);
            }
        }

        if (tools_bar_open_ && ext_drawer_open_) {
            Gdiplus::RectF fl_rc(14.0f, 114.0f, 170.0f, 26.0f);
            g.DrawString(L"Расширения из браузера:", -1, &f_ui, fl_rc, &sf_left, &br_txt);
            Gdiplus::RectF st_rc(14.0f, 143.0f, static_cast<float>(w - 28), 20.0f);
            std::wstring ws = utf8_to_wide(ext_status_text_);
            g.DrawString(ws.c_str(), -1, &f_small, st_rc, &sf_left, &br_muted);

            int list_y = 168;
            int row_h = 38;
            int row_gap = 4;
            int max_vis = 4;
            int total = static_cast<int>(filtered_ext_indices_.size());
            bool has_scroll = (total > max_vis);
            int card_w = (has_scroll ? (w - 42) : (w - 14)) - 14;

            if (total == 0) {
                Gdiplus::RectF empty_rc(14.0f, static_cast<float>(list_y), static_cast<float>(w - 28), 140.0f);
                Gdiplus::SolidBrush br_ec(Gdiplus::Color(255, 24, 27, 39));
                fill_round_rect(g, empty_rc, 12.0f, br_ec);
                g.DrawString(L"Расширения не найдены. Выберите другой браузер или нажмите «+ Добавить папку».",
                             -1, &f_ui, empty_rc, &sf_center, &br_muted);
            } else {
                Gdiplus::SolidBrush br_card(Gdiplus::Color(255, 26, 29, 43));
                Gdiplus::Pen pen_card(Gdiplus::Color(24, 255, 255, 255), 1.0f);
                Gdiplus::SolidBrush br_err(Gdiplus::Color(255, 245, 105, 112));
                Gdiplus::SolidBrush br_ok(Gdiplus::Color(255, 76, 217, 132));

                for (int i = 0; i < max_vis && (ext_scroll_offset_ + i) < total; ++i) {
                    const auto& ext = all_extensions_[filtered_ext_indices_[ext_scroll_offset_ + i]];
                    float ry = static_cast<float>(list_y + i * (row_h + row_gap));
                    Gdiplus::RectF cr(14.0f, ry, static_cast<float>(card_w), static_cast<float>(row_h));
                    fill_round_rect(g, cr, 10.0f, br_card);
                    stroke_round_rect(g, cr, 10.0f, pen_card);

                    float text_x = 74.0f;
                    float text_w = std::max(80.0f, static_cast<float>(card_w) - 240.0f);
                    Gdiplus::RectF nr(text_x, ry + 3.0f, text_w, 17.0f);
                    g.DrawString(utf8_to_wide(ext.name).c_str(), -1, &f_btn, nr, &sf_left, &br_txt);

                    std::string meta = "v" + ext.version + " · " + ext.browser_name + " (" + ext.profile_name + ")";
                    if (!ext.last_error.empty()) meta += " · " + ext.last_error;
                    else if (ext.is_loaded) meta += " · Активно";
                    Gdiplus::RectF mr(text_x, ry + 19.0f, text_w, 15.0f);
                    g.DrawString(utf8_to_wide(meta).c_str(), -1, &f_small, mr, &sf_left,
                                 !ext.last_error.empty() ? &br_err : (ext.is_loaded ? &br_ok : &br_muted));
                }
            }
        }

        if (!wv_webview_) {
            Gdiplus::RectF ph_rc(0.0f, static_cast<float>(web_top), static_cast<float>(w), static_cast<float>(h - web_top));
            g.DrawString(L"Загрузка YouTube Music...", -1, &f_title, ph_rc, &sf_center, &br_muted);
        }

        for (int idx = 0; idx < static_cast<int>(panel_buttons_.size()); ++idx) {
            const auto& b = panel_buttons_[idx];
            Gdiplus::RectF r(static_cast<float>(b.rc.left), static_cast<float>(b.rc.top),
                             static_cast<float>(b.rc.right - b.rc.left), static_cast<float>(b.rc.bottom - b.rc.top));
            bool hov = (hovered_btn_idx_ == idx) && b.enabled;
            bool prs = (pressed_btn_idx_ == idx) && b.enabled;

            if (b.toggle_switch) {
                if (!b.label.empty()) {
                    Gdiplus::RectF lbl_r(r.X, r.Y, r.Width - 44.0f, r.Height);
                    g.DrawString(utf8_to_wide(b.label).c_str(), -1, &f_ui, lbl_r, &sf_left, &br_sec);
                }
                float sw_x = b.label.empty() ? r.X : (r.X + r.Width - 40.0f);
                Gdiplus::RectF sw_r(sw_x, r.Y + (r.Height - 22.0f) * 0.5f, 40.0f, 22.0f);
                Gdiplus::SolidBrush br_tr(b.toggle_on
                    ? Gdiplus::Color(255, 238, 46, 84)
                    : (hov ? Gdiplus::Color(255, 58, 63, 86) : Gdiplus::Color(255, 42, 46, 64)));
                fill_round_rect(g, sw_r, 11.0f, br_tr);

                float knob_x = b.toggle_on ? (sw_r.X + sw_r.Width - 19.0f) : (sw_r.X + 3.0f);
                Gdiplus::RectF knob(knob_x, sw_r.Y + 3.0f, 16.0f, 16.0f);
                fill_round_rect(g, knob, 8.0f, br_white);
                continue;
            }

            if (b.dropdown_pill) {
                bool is_open = (dropdown_hwnd_ && IsWindowVisible(dropdown_hwnd_) &&
                                ((b.id == ID_BTN_BROWSER_DROP && dropdown_kind_ == 1) ||
                                 (b.id == ID_BTN_EXT_FILTER_DROP && dropdown_kind_ == 2)));
                Gdiplus::SolidBrush br_dp(is_open ? Gdiplus::Color(255, 48, 48, 60)
                                        : (hov ? Gdiplus::Color(255, 44, 44, 54) : Gdiplus::Color(255, 34, 34, 42)));
                fill_round_rect(g, r, 9.0f, br_dp);
                Gdiplus::Pen pen_dp(is_open ? Gdiplus::Color(200, 255, 51, 88)
                                  : Gdiplus::Color(hov ? 65 : 28, 255, 255, 255), 1.0f);
                stroke_round_rect(g, r, 9.0f, pen_dp);

                Gdiplus::RectF tr(r.X + 11.0f, r.Y, r.Width - 32.0f, r.Height);
                g.DrawString(utf8_to_wide(b.label).c_str(), -1, &f_ui, tr, &sf_left, &br_txt);
                Gdiplus::RectF cr(r.X + r.Width - 24.0f, r.Y, 18.0f, r.Height);
                g.DrawString(is_open ? L"▴" : L"▾", -1, &f_small, cr, &sf_center, &br_muted);
                continue;
            }

            float rad = b.pill_group_item ? 8.0f : 9.0f;
            if (b.accent) {
                Gdiplus::Color c1 = prs ? Gdiplus::Color(255, 196, 26, 58)
                                  : (hov ? Gdiplus::Color(255, 255, 68, 102) : Gdiplus::Color(255, 238, 44, 80));
                Gdiplus::Color c2 = prs ? Gdiplus::Color(255, 175, 18, 48)
                                  : (hov ? Gdiplus::Color(255, 230, 36, 72) : Gdiplus::Color(255, 208, 24, 60));
                Gdiplus::LinearGradientBrush br_acc(
                    Gdiplus::PointF(r.X, r.Y), Gdiplus::PointF(r.X, r.Y + r.Height), c1, c2);
                fill_round_rect(g, r, rad, br_acc);
            } else if (b.danger_hover && (hov || prs)) {
                Gdiplus::SolidBrush br_d(prs ? Gdiplus::Color(255, 195, 42, 54) : Gdiplus::Color(255, 226, 58, 70));
                fill_round_rect(g, r, rad, br_d);
            } else {
                Gdiplus::Color bg = !b.enabled ? Gdiplus::Color(160, 28, 28, 34)
                                  : (prs ? Gdiplus::Color(255, 62, 62, 76)
                                  : (hov ? Gdiplus::Color(255, 50, 50, 64)
                                  : (b.pill_group_item ? Gdiplus::Color(0, 0, 0, 0) : Gdiplus::Color(255, 36, 36, 46))));
                Gdiplus::SolidBrush br_b(bg);
                fill_round_rect(g, r, rad, br_b);
                if (!b.pill_group_item) {
                    Gdiplus::Pen pen_b(Gdiplus::Color(hov ? 52 : 24, 255, 255, 255), 1.0f);
                    stroke_round_rect(g, r, rad, pen_b);
                }
            }

            Gdiplus::SolidBrush br_fg(!b.enabled ? Gdiplus::Color(255, 96, 102, 122)
                                    : (b.accent || (b.danger_hover && hov) ? Gdiplus::Color(255, 255, 255, 255)
                                    : Gdiplus::Color(255, 230, 234, 244)));
            g.DrawString(utf8_to_wide(b.label).c_str(), -1, b.accent ? &f_btn : &f_ui, r, &sf_center, &br_fg);
        }

        Gdiplus::Pen pen_win(Gdiplus::Color(48, 255, 255, 255), 1.0f);
        g.DrawRectangle(&pen_win, 0, 0, w - 1, h - 1);
    }

    BitBlt(hdc, 0, 0, w, h, memdc, 0, 0, SRCCOPY);
    SelectObject(memdc, oldbmp);
    DeleteObject(bmp);
    DeleteDC(memdc);
}

void YtmEngine::open_dropdown(int kind, const RECT& anchor_client_rc) {
    if (dropdown_hwnd_ && IsWindowVisible(dropdown_hwnd_) && dropdown_kind_ == kind) {
        close_dropdown();
        return;
    }
    close_dropdown();

    dropdown_kind_ = kind;
    dropdown_items_.clear();
    dropdown_hover_ = -1;

    auto snap = settings_.snapshot();
    if (kind == 1) {
        for (const auto& b : browsers_) {
            DropdownItem it;
            it.id = b.id;
            it.title = b.name;
            if (b.is_default && b.is_chromium) {
                it.badge = "По умолч. · " + std::to_string(b.extension_count) + " расш.";
            } else if (b.is_default) {
                it.badge = "По умолчанию";
            } else if (b.is_chromium) {
                it.badge = std::to_string(b.extension_count) + " расш.";
            } else {
                it.badge = "WebView2";
            }
            it.selected = (b.id == snap.selected_browser_id);
            dropdown_items_.push_back(std::move(it));
        }
    } else if (kind == 2) {
        dropdown_items_.push_back({"", "Все браузеры", "", ext_filter_browser_id_.empty()});
        for (const auto& b : browsers_) {
            if (!b.is_chromium) continue;
            DropdownItem it;
            it.id = b.id;
            it.title = b.name;
            it.badge = std::to_string(b.extension_count) + " расш.";
            it.selected = (b.id == ext_filter_browser_id_);
            dropdown_items_.push_back(std::move(it));
        }
    }

    if (dropdown_items_.empty()) return;

    HINSTANCE hinst = dll_hinstance();
    WNDCLASSEXW wc{};
    wc.cbSize = sizeof(wc);
    wc.lpfnWndProc = dropdown_wnd_proc;
    wc.hInstance = hinst;
    wc.hCursor = LoadCursorW(nullptr, IDC_HAND);
    wc.hbrBackground = brush_card_;
    wc.lpszClassName = kClsDropdown;
    RegisterClassExW(&wc);

    POINT pt{anchor_client_rc.left, anchor_client_rc.bottom + 4};
    ClientToScreen(panel_hwnd_, &pt);

    int item_h = 34;
    int dw = std::max(310, static_cast<int>(anchor_client_rc.right - anchor_client_rc.left));
    int dh = static_cast<int>(dropdown_items_.size()) * item_h + 12;

    dropdown_hwnd_ = CreateWindowExW(
        WS_EX_TOOLWINDOW | WS_EX_TOPMOST,
        kClsDropdown, L"",
        WS_POPUP,
        pt.x, pt.y, dw, dh,
        panel_hwnd_, nullptr, hinst, this);

    if (dropdown_hwnd_) {
        apply_dark_window_style(dropdown_hwnd_, true);
        SetWindowPos(dropdown_hwnd_, HWND_TOPMOST, pt.x, pt.y, dw, dh, SWP_SHOWWINDOW | SWP_NOACTIVATE);
        ShowWindow(dropdown_hwnd_, SW_SHOWNOACTIVATE);
        InvalidateRect(panel_hwnd_, nullptr, FALSE);
    }
}

void YtmEngine::close_dropdown() {
    if (dropdown_hwnd_) {
        DestroyWindow(dropdown_hwnd_);
        dropdown_hwnd_ = nullptr;
    }
    dropdown_kind_ = 0;
    dropdown_hover_ = -1;
    dropdown_tracking_ = false;
    if (panel_hwnd_) InvalidateRect(panel_hwnd_, nullptr, FALSE);
}

void YtmEngine::paint_dropdown(HDC hdc, int w, int h) {
    HDC memdc = CreateCompatibleDC(hdc);
    HBITMAP bmp = CreateCompatibleBitmap(hdc, w, h);
    HGDIOBJ oldbmp = SelectObject(memdc, bmp);

    {
        Gdiplus::Graphics g(memdc);
        g.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);
        g.SetTextRenderingHint(Gdiplus::TextRenderingHintClearTypeGridFit);

        Gdiplus::SolidBrush br_bg(Gdiplus::Color(255, 22, 25, 36));
        g.FillRectangle(&br_bg, 0, 0, w, h);

        Gdiplus::FontFamily fam(L"Segoe UI");
        Gdiplus::Font f_ui(&fam, 13.0f, Gdiplus::FontStyleRegular, Gdiplus::UnitPixel);
        Gdiplus::Font f_bold(&fam, 13.0f, Gdiplus::FontStyleBold, Gdiplus::UnitPixel);
        Gdiplus::Font f_badge(&fam, 11.0f, Gdiplus::FontStyleRegular, Gdiplus::UnitPixel);

        Gdiplus::StringFormat sf_left;
        sf_left.SetAlignment(Gdiplus::StringAlignmentNear);
        sf_left.SetLineAlignment(Gdiplus::StringAlignmentCenter);
        sf_left.SetTrimming(Gdiplus::StringTrimmingEllipsisCharacter);
        sf_left.SetFormatFlags(Gdiplus::StringFormatFlagsNoWrap);

        Gdiplus::StringFormat sf_right;
        sf_right.SetAlignment(Gdiplus::StringAlignmentFar);
        sf_right.SetLineAlignment(Gdiplus::StringAlignmentCenter);
        sf_right.SetFormatFlags(Gdiplus::StringFormatFlagsNoWrap);

        Gdiplus::SolidBrush br_txt(Gdiplus::Color(255, 238, 240, 248));
        Gdiplus::SolidBrush br_acc(Gdiplus::Color(255, 255, 78, 108));
        Gdiplus::SolidBrush br_muted(Gdiplus::Color(255, 146, 154, 178));

        int item_h = 34;
        for (int i = 0; i < static_cast<int>(dropdown_items_.size()); ++i) {
            const auto& it = dropdown_items_[i];
            float y = 6.0f + i * item_h;
            Gdiplus::RectF r(6.0f, y, static_cast<float>(w - 12), static_cast<float>(item_h - 2));

            if (i == dropdown_hover_) {
                Gdiplus::SolidBrush br_h(Gdiplus::Color(255, 42, 47, 68));
                fill_round_rect(g, r, 8.0f, br_h);
            } else if (it.selected) {
                Gdiplus::SolidBrush br_s(Gdiplus::Color(48, 238, 46, 84));
                fill_round_rect(g, r, 8.0f, br_s);
            }

            if (it.selected) {
                Gdiplus::RectF chk(14.0f, y, 18.0f, static_cast<float>(item_h - 2));
                g.DrawString(L"✓", -1, &f_bold, chk, &sf_left, &br_acc);
            }

            float badge_w = it.badge.empty() ? 0.0f : 128.0f;
            Gdiplus::RectF tr(34.0f, y, static_cast<float>(w - 48) - badge_w, static_cast<float>(item_h - 2));
            g.DrawString(utf8_to_wide(it.title).c_str(), -1, it.selected ? &f_bold : &f_ui, tr, &sf_left, &br_txt);

            if (!it.badge.empty()) {
                Gdiplus::RectF br(static_cast<float>(w) - badge_w - 14.0f, y, badge_w, static_cast<float>(item_h - 2));
                g.DrawString(utf8_to_wide(it.badge).c_str(), -1, &f_badge, br, &sf_right, &br_muted);
            }
        }

        Gdiplus::Pen pen_b(Gdiplus::Color(55, 255, 255, 255), 1.0f);
        g.DrawRectangle(&pen_b, 0, 0, w - 1, h - 1);
    }

    BitBlt(hdc, 0, 0, w, h, memdc, 0, 0, SRCCOPY);
    SelectObject(memdc, oldbmp);
    DeleteObject(bmp);
    DeleteDC(memdc);
}

void YtmEngine::on_dropdown_select(int idx) {
    if (idx < 0 || idx >= static_cast<int>(dropdown_items_.size())) return;
    int kind = dropdown_kind_;
    std::string chosen_id = dropdown_items_[idx].id;
    close_dropdown();

    if (kind == 1) {
        for (const auto& b : browsers_) {
            if (b.id == chosen_id) {
                auto s = settings_.snapshot();
                s.selected_browser_id = b.id;
                s.selected_browser_path = b.exe_path;
                settings_.update(s);
                if (b.is_chromium) ext_filter_browser_id_ = b.id;
                else ext_filter_browser_id_.clear();
                rebuild_filtered_extensions();
                apply_selected_browser_to_webview(true);
                panel_feedback_ = "Браузер в WebView: " + b.name + (b.is_default ? " (по умолч.)" : "");
                panel_feedback_is_err_ = false;
                layout_panel();
                break;
            }
        }
    } else if (kind == 2) {
        ext_filter_browser_id_ = chosen_id;
        ext_scroll_offset_ = 0;
        rebuild_filtered_extensions();
        layout_panel();
    }
}

void YtmEngine::handle_panel_action(int id, int param) {
    if (id != ID_BTN_BROWSER_DROP && id != ID_BTN_EXT_FILTER_DROP) {
        close_dropdown();
    }
    switch (id) {
        case ID_BTN_BACK:
            if (wv_webview_) wv_webview_->GoBack();
            break;
        case ID_BTN_RELOAD:
            if (wv_webview_) wv_webview_->Reload();
            break;
        case ID_BTN_HOME:
            navigate_url("https://music.youtube.com/");
            break;
        case ID_BTN_TOGGLE_TOOLS:
            tools_bar_open_ = !tools_bar_open_;
            if (!tools_bar_open_) {
                ext_drawer_open_ = false;
                close_dropdown();
            }
            layout_panel();
            break;
        case ID_BTN_SIGNIN:
            navigate_url("https://accounts.google.com/ServiceLogin?service=youtube&continue=https%3A%2F%2Fmusic.youtube.com%2F");
            break;
        case ID_BTN_CLOSE:
            hide_panel();
            break;
        case ID_BTN_BROWSER_DROP:
            for (const auto& b : panel_buttons_) {
                if (b.id == ID_BTN_BROWSER_DROP) { open_dropdown(1, b.rc); break; }
            }
            break;
        case ID_BTN_EXT_FILTER_DROP:
            for (const auto& b : panel_buttons_) {
                if (b.id == ID_BTN_EXT_FILTER_DROP) { open_dropdown(2, b.rc); break; }
            }
            break;
        case ID_BTN_RESCAN:
            rescan_browsers_and_extensions();
            panel_feedback_ = "Браузеры и расширения обновлены";
            panel_feedback_is_err_ = false;
            layout_panel();
            break;
        case ID_CHK_EXT_ENABLED: {
            auto s = settings_.snapshot();
            s.extensions_enabled = !s.extensions_enabled;
            settings_.update(s);
            if (s.extensions_enabled && s.enabled_extension_paths.empty()) {
                tools_bar_open_ = true;
                ext_drawer_open_ = true;
            }
            ext_status_text_ = s.extensions_enabled
                ? "Включение расширений..."
                : "Отключение расширений...";
            layout_panel();
            sync_profile_extensions(true);
            break;
        }
        case ID_BTN_EXT_DRAWER:
            ext_drawer_open_ = !ext_drawer_open_;
            layout_panel();
            break;
        case ID_BTN_EXT_CLOSE_DRAWER:
            ext_drawer_open_ = false;
            layout_panel();
            break;
        case ID_BTN_EXT_ADD_FOLDER:
            on_add_extension_folder();
            break;
        case ID_BTN_EXT_APPLY:
            ext_status_text_ = "Быстрая синхронизация расширений...";
            InvalidateRect(panel_hwnd_, nullptr, FALSE);
            sync_profile_extensions(true);
            break;
        case ID_BTN_EXT_SCROLL_UP:
            ext_scroll_offset_ = std::max(0, ext_scroll_offset_ - 1);
            layout_panel();
            break;
        case ID_BTN_EXT_SCROLL_DN:
            ext_scroll_offset_++;
            layout_panel();
            break;
        case ID_BTN_EXT_ROW_TOGGLE:
            on_toggle_extension_at(param);
            break;
        case ID_BTN_EXT_ROW_OPEN:
            on_open_extension_ui_at(param);
            break;
        case ID_BTN_EXT_ROW_REMOVE:
            on_remove_extension_at(param);
            break;
    }
}

void YtmEngine::open_oauth_popup_window(ICoreWebView2NewWindowRequestedEventArgs* args) {
    if (!wv_env_ || !args) return;

    ICoreWebView2Deferral* deferral = nullptr;
    if (FAILED(args->GetDeferral(&deferral)) || !deferral) return;

    HINSTANCE hinst = dll_hinstance();
    WNDCLASSEXW wc{};
    wc.cbSize = sizeof(wc);
    wc.lpfnWndProc = popup_wnd_proc;
    wc.hInstance = hinst;
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wc.hbrBackground = brush_bg_;
    wc.lpszClassName = kClsPopup;
    RegisterClassExW(&wc);

    RECT prc{};
    GetWindowRect(panel_hwnd_, &prc);
    int pw = 520, ph = 660;
    int px = prc.left + ((prc.right - prc.left) - pw) / 2;
    int py = prc.top + ((prc.bottom - prc.top) - ph) / 2;

    auto* pop = new ExtPopup();
    pop->hwnd = CreateWindowExW(
        WS_EX_TOOLWINDOW | WS_EX_TOPMOST,
        kClsPopup, L"Авторизация Google — YouTube Music",
        WS_POPUP | WS_CAPTION | WS_SYSMENU | WS_THICKFRAME | WS_CLIPCHILDREN,
        px, py, pw, ph, panel_hwnd_, nullptr, hinst, this);

    if (!pop->hwnd) {
        delete pop;
        deferral->Complete();
        deferral->Release();
        return;
    }
    SetPropW(pop->hwnd, L"YtmExtPopupPtr", pop);
    apply_dark_window_style(pop->hwnd, true);
    SetWindowPos(pop->hwnd, HWND_TOPMOST, px, py, pw, ph, SWP_SHOWWINDOW);
    ShowWindow(pop->hwnd, SW_SHOW);
    BringWindowToTop(pop->hwnd);
    SetForegroundWindow(pop->hwnd);
    ext_popups_.push_back(pop);

    args->AddRef();
    auto alive = alive_token_;
    wv_env_->CreateCoreWebView2Controller(
        pop->hwnd,
        make_CtrlHandler([this, alive, pop, args, deferral](HRESULT hr, ICoreWebView2Controller* ctrl) -> HRESULT {
            if (!alive || !alive->load()) {
                if (ctrl) ctrl->Close();
                deferral->Complete();
                deferral->Release();
                args->Release();
                return S_OK;
            }
            if (SUCCEEDED(hr) && ctrl && IsWindow(pop->hwnd)) {
                pop->controller = ctrl;
                pop->controller->AddRef();
                ICoreWebView2Controller2* c2 = nullptr;
                if (SUCCEEDED(ctrl->QueryInterface(IID_PPV_ARGS(&c2))) && c2) {
                    c2->put_DefaultBackgroundColor({255, 14, 16, 22});
                    c2->Release();
                }
                RECT rc{};
                GetClientRect(pop->hwnd, &rc);
                pop->controller->put_Bounds(rc);
                pop->controller->put_IsVisible(TRUE);
                pop->controller->get_CoreWebView2(&pop->webview);
                if (pop->webview) {
                    EventRegistrationToken tok{};
                    pop->webview->add_WindowCloseRequested(
                        make_CloseReqHandler([alive, pop](ICoreWebView2*, IUnknown*) -> HRESULT {
                            if (alive && alive->load() && pop->hwnd && IsWindow(pop->hwnd)) {
                                PostMessageW(pop->hwnd, WM_CLOSE, 0, 0);
                            }
                            return S_OK;
                        }), &tok);
                    args->put_NewWindow(pop->webview);
                    args->put_Handled(TRUE);
                }
            }
            deferral->Complete();
            deferral->Release();
            args->Release();
            return S_OK;
        }));
}

void YtmEngine::init_webview2(bool with_extensions) {
    if (wv_initializing_ || !panel_hwnd_) return;
    wv_initializing_ = true;

    std::string data_dir = settings_.data_dir();
    if (data_dir.empty()) {
        wchar_t tmp[MAX_PATH]{};
        GetTempPathW(MAX_PATH, tmp);
        data_dir = wide_to_utf8(tmp) + "OvergridYTMusic";
    }
    std::wstring user_data = utf8_to_wide(data_dir + "\\webview2_profile");
    CreateDirectoryW(user_data.c_str(), nullptr);

    auto opts = Microsoft::WRL::Make<CoreWebView2EnvironmentOptions>();
    // Always keep browser extensions capability enabled so toggling extensions never requires
    // destroying and cold-restarting the WebView2 Chromium process.
    (void)with_extensions;
    opts->put_AreBrowserExtensionsEnabled(TRUE);
    opts->put_AdditionalBrowserArguments(
        L"--autoplay-policy=no-user-gesture-required "
        L"--disable-background-timer-throttling "
        L"--disable-renderer-backgrounding "
        L"--disable-backgrounding-occluded-windows");

    auto alive = alive_token_;
    HRESULT hr = CreateCoreWebView2EnvironmentWithOptions(
        nullptr,
        user_data.c_str(),
        opts.Get(),
        make_EnvHandler([this, alive](HRESULT hr_env, ICoreWebView2Environment* env) -> HRESULT {
            if (!alive || !alive->load() || !panel_hwnd_ || !IsWindow(panel_hwnd_)) return S_OK;
            if (FAILED(hr_env) || !env) {
                wv_initializing_ = false;
                panel_feedback_ = "Ошибка WebView2 Runtime";
                panel_feedback_is_err_ = true;
                {
                    std::lock_guard<std::mutex> lk(state_mtx_);
                    state_.status_text = "Ошибка WebView2";
                    state_.error_text = "Не удалось инициализировать WebView2 Runtime.";
                    state_.state_revision++;
                }
                if (on_log_) on_log_(true, "WebView2 environment creation failed");
                notify_ui();
                InvalidateRect(panel_hwnd_, nullptr, FALSE);
                return S_OK;
            }

            wv_env_ = env;
            wv_env_->AddRef();

            wv_env_->CreateCoreWebView2Controller(
                panel_hwnd_,
                make_CtrlHandler([this, alive](HRESULT hr_ctrl, ICoreWebView2Controller* ctrl) -> HRESULT {
                    if (!alive || !alive->load() || !panel_hwnd_ || !IsWindow(panel_hwnd_)) {
                        if (ctrl) ctrl->Close();
                        return S_OK;
                    }
                    wv_initializing_ = false;
                    if (FAILED(hr_ctrl) || !ctrl) {
                        if (on_log_) on_log_(true, "WebView2 controller creation failed");
                        return S_OK;
                    }

                    wv_controller_ = ctrl;
                    wv_controller_->AddRef();

                    ICoreWebView2Controller2* ctrl2 = nullptr;
                    if (SUCCEEDED(wv_controller_->QueryInterface(IID_PPV_ARGS(&ctrl2))) && ctrl2) {
                        COREWEBVIEW2_COLOR dark_bg{255, 14, 16, 22};
                        ctrl2->put_DefaultBackgroundColor(dark_bg);
                        ctrl2->Release();
                    }

                    wv_controller_->get_CoreWebView2(&wv_webview_);
                    if (wv_webview_) {
                        ICoreWebView2Settings* st = nullptr;
                        if (SUCCEEDED(wv_webview_->get_Settings(&st)) && st) {
                            st->put_IsStatusBarEnabled(FALSE);
                            st->put_AreDefaultContextMenusEnabled(TRUE);
                            // Disable native alert/confirm/beforeunload dialogs so ScriptDialogOpening
                            // auto-accepts "Leave page?" silently without ever blocking or opening UI!
                            st->put_AreDefaultScriptDialogsEnabled(FALSE);

                            ICoreWebView2Settings2* st2 = nullptr;
                            if (SUCCEEDED(st->QueryInterface(IID_PPV_ARGS(&st2))) && st2) {
                                LPWSTR ua = nullptr;
                                if (SUCCEEDED(st2->get_UserAgent(&ua)) && ua) {
                                    default_webview_ua_ = wide_to_utf8(ua);
                                    active_webview_ua_ = default_webview_ua_;
                                    CoTaskMemFree(ua);
                                }
                                st2->Release();
                            }
                            st->Release();
                        }

                        apply_selected_browser_to_webview(false);

                        std::wstring wbridge = utf8_to_wide(get_ytm_bridge_script());
                        wv_webview_->AddScriptToExecuteOnDocumentCreated(wbridge.c_str(), nullptr);

                        EventRegistrationToken tok{};
                        wv_webview_->add_ScriptDialogOpening(
                            make_ScriptDialogHandler([alive](ICoreWebView2*, ICoreWebView2ScriptDialogOpeningEventArgs* args) -> HRESULT {
                                if (alive && alive->load() && args) {
                                    args->Accept();
                                }
                                return S_OK;
                            }), &tok);

                        wv_webview_->add_WebMessageReceived(
                            make_MsgHandler([this, alive](ICoreWebView2*, ICoreWebView2WebMessageReceivedEventArgs* args) -> HRESULT {
                                if (!alive || !alive->load()) return S_OK;
                                LPWSTR msg = nullptr;
                                if (SUCCEEDED(args->TryGetWebMessageAsString(&msg)) && msg) {
                                    std::string s = wide_to_utf8(msg);
                                    CoTaskMemFree(msg);
                                    handle_web_message(s);
                                }
                                return S_OK;
                            }), &tok);

                        wv_webview_->add_NavigationCompleted(
                            make_NavHandler([this, alive](ICoreWebView2*, ICoreWebView2NavigationCompletedEventArgs* args) -> HRESULT {
                                if (!alive || !alive->load()) return S_OK;
                                BOOL ok = TRUE;
                                if (args) args->get_IsSuccess(&ok);
                                if (!ok) {
                                    panel_feedback_ = "Нет доступа к music.youtube.com (проверьте сеть/VPN)";
                                    panel_feedback_is_err_ = true;
                                    InvalidateRect(panel_hwnd_, nullptr, FALSE);
                                } else if (panel_feedback_is_err_) {
                                    panel_feedback_.clear();
                                    panel_feedback_is_err_ = false;
                                    InvalidateRect(panel_hwnd_, nullptr, FALSE);
                                }
                                int vol = settings_.snapshot().volume;
                                run_js("window.__overgridYtm && window.__overgridYtm.setVolume(" + std::to_string(vol) + ");");
                                for (const auto& s : pending_scripts_) run_js(s);
                                pending_scripts_.clear();
                                return S_OK;
                            }), &tok);

                        wv_webview_->add_NewWindowRequested(
                            make_NewWinHandler([this, alive](ICoreWebView2*, ICoreWebView2NewWindowRequestedEventArgs* args) -> HRESULT {
                                if (!alive || !alive->load()) return S_OK;
                                open_oauth_popup_window(args);
                                return S_OK;
                            }), &tok);

                        {
                            std::lock_guard<std::mutex> lk(state_mtx_);
                            state_.is_ready = true;
                            state_.status_text = "Загрузка YouTube Music...";
                            state_.state_revision++;
                        }
                        notify_ui();

                        sync_webview_bounds_and_visibility();

                        auto start_nav = [this, alive]() {
                            if (!alive || !alive->load() || !wv_webview_) return;
                            if (pending_navigate_signin_) {
                                pending_navigate_signin_ = false;
                                navigate_url("https://accounts.google.com/ServiceLogin?service=youtube&continue=https%3A%2F%2Fmusic.youtube.com%2F");
                            } else {
                                navigate_url("https://music.youtube.com/");
                            }
                        };

                        // Sync extensions BEFORE the first navigation so VPN/adblock extensions
                        // are already active on the very first request to music.youtube.com.
                        sync_profile_extensions(false, start_nav);
                    }

                    layout_panel();
                    return S_OK;
                }));
            return S_OK;
        }));

    if (FAILED(hr)) {
        wv_initializing_ = false;
    }
}

void YtmEngine::recreate_webview2_for_extensions() {
    close_all_extension_popups();
    if (wv_controller_) {
        wv_controller_->Close();
        wv_controller_->Release();
        wv_controller_ = nullptr;
    }
    if (wv_webview_) { wv_webview_->Release(); wv_webview_ = nullptr; }
    if (wv_env_) { wv_env_->Release(); wv_env_ = nullptr; }
    init_webview2(settings_.snapshot().extensions_enabled);
}

void YtmEngine::sync_profile_extensions(bool reload_if_changed, std::function<void()> on_done) {
    if (!wv_webview_) {
        if (on_done) on_done();
        return;
    }

    ICoreWebView2_13* wv13 = nullptr;
    if (FAILED(wv_webview_->QueryInterface(IID_PPV_ARGS(&wv13))) || !wv13) {
        if (on_done) on_done();
        return;
    }
    ICoreWebView2Profile* prof = nullptr;
    if (FAILED(wv13->get_Profile(&prof)) || !prof) {
        wv13->Release();
        if (on_done) on_done();
        return;
    }
    ICoreWebView2Profile7* prof7 = nullptr;
    if (FAILED(prof->QueryInterface(IID_PPV_ARGS(&prof7))) || !prof7) {
        prof->Release();
        wv13->Release();
        if (on_done) on_done();
        return;
    }
    prof->Release();
    wv13->Release();

    uint64_t seq = ++ext_sync_seq_;
    uint64_t t0 = GetTickCount64();
    auto alive = alive_token_;

    // Keep prof7 alive across GetBrowserExtensions + optional AddBrowserExtension calls
    HRESULT hr = prof7->GetBrowserExtensions(
        make_GetExtsHandler([this, alive, prof7, seq, t0, reload_if_changed, on_done = std::move(on_done)](
            HRESULT hr_list, ICoreWebView2BrowserExtensionList* list) mutable -> HRESULT {
            if (!alive || !alive->load() || seq != ext_sync_seq_) {
                prof7->Release();
                return S_OK;
            }

            if (FAILED(hr_list) || !list) {
                prof7->Release();
                if (on_done) on_done();
                return S_OK;
            }

            struct InstalledExt {
                ICoreWebView2BrowserExtension* ptr = nullptr;
                std::string id;
                std::string name;
                bool is_enabled = false;
                bool claimed = false;
            };
            std::map<std::string, InstalledExt> installed_by_id;
            std::map<std::string, std::string> id_by_name_lower;

            UINT32 count = 0;
            list->get_Count(&count);
            for (UINT32 i = 0; i < count; ++i) {
                ICoreWebView2BrowserExtension* be = nullptr;
                if (SUCCEEDED(list->GetValueAtIndex(i, &be)) && be) {
                    LPWSTR wid = nullptr;
                    LPWSTR wname = nullptr;
                    BOOL is_en = FALSE;
                    be->get_Id(&wid);
                    be->get_Name(&wname);
                    be->get_IsEnabled(&is_en);

                    std::string sid = wid ? wide_to_utf8(wid) : "";
                    std::string sname = wname ? wide_to_utf8(wname) : "";
                    if (wid) CoTaskMemFree(wid);
                    if (wname) CoTaskMemFree(wname);

                    if (!sid.empty()) {
                        InstalledExt ie;
                        ie.ptr = be; // transfers ref from GetValueAtIndex
                        ie.id = sid;
                        ie.name = sname;
                        ie.is_enabled = (is_en != FALSE);
                        installed_by_id[sid] = ie;
                        if (!sname.empty()) {
                            id_by_name_lower[to_lower_ascii(sname)] = sid;
                        }
                    } else {
                        be->Release();
                    }
                }
            }

            auto snap = settings_.snapshot();
            bool master_enabled = snap.extensions_enabled;

            struct Barrier {
                std::atomic<int> remaining{1}; // +1 guard while queueing work
                std::atomic<bool> any_changed{false};
                std::atomic<int> failed{0};
                uint64_t seq = 0;
                uint64_t t0 = 0;
                bool reload_if_changed = false;
                std::function<void()> on_done;
                ICoreWebView2Profile7* prof7 = nullptr;

                ~Barrier() {
                    if (prof7) prof7->Release();
                }
            };
            auto barrier = std::make_shared<Barrier>();
            barrier->seq = seq;
            barrier->t0 = t0;
            barrier->reload_if_changed = reload_if_changed;
            barrier->on_done = std::move(on_done);
            barrier->prof7 = prof7; // transfers ref to barrier

            auto finish_one = [this, alive, barrier]() {
                if (barrier->remaining.fetch_sub(1) != 1) return;
                if (!alive || !alive->load() || barrier->seq != ext_sync_seq_) return;

                // Persist updated loaded_extension_ids once
                auto s = settings_.snapshot();
                int active_cnt = 0;
                for (const auto& e : all_extensions_) {
                    if (!e.loaded_id.empty()) {
                        s.loaded_extension_ids[e.source_path] = e.loaded_id;
                    }
                    if (e.is_enabled && e.is_loaded && s.extensions_enabled) {
                        ++active_cnt;
                    }
                }
                settings_.update(s);

                uint64_t elapsed = GetTickCount64() - barrier->t0;
                bool changed = barrier->any_changed.load();
                int failed = barrier->failed.load();

                if (failed > 0) {
                    ext_status_text_ = "Синхронизировано с ошибками (" + std::to_string(failed) +
                                       ") · активно: " + std::to_string(active_cnt) +
                                       " (" + std::to_string(elapsed) + " мс)";
                    panel_feedback_ = "Ошибки расширений (" + std::to_string(failed) + ")";
                    panel_feedback_is_err_ = true;
                } else if (!changed) {
                    ext_status_text_ = "Изменений нет · активно расширений: " +
                                       std::to_string(active_cnt) + " (" + std::to_string(elapsed) + " мс)";
                    panel_feedback_ = "Расширения: активно " + std::to_string(active_cnt) +
                                      " (" + std::to_string(elapsed) + " мс)";
                    panel_feedback_is_err_ = false;
                } else {
                    ext_status_text_ = "Применено за " + std::to_string(elapsed) +
                                       " мс · активно расширений: " + std::to_string(active_cnt);
                    panel_feedback_ = s.extensions_enabled
                        ? ("Расширения применены (" + std::to_string(active_cnt) + " · " + std::to_string(elapsed) + " мс)")
                        : ("Расширения отключены (" + std::to_string(elapsed) + " мс)");
                    panel_feedback_is_err_ = false;
                }

                layout_panel();

                if (barrier->on_done) {
                    auto cb = std::move(barrier->on_done);
                    cb();
                } else if (barrier->reload_if_changed && changed && wv_webview_) {
                    wv_webview_->Reload();
                }
            };

            struct InstallTask {
                std::string source_path;
            };
            std::vector<InstallTask> to_install;

            bool matched_any_new_id = false;
            for (auto& ext : all_extensions_) {
                bool want_active = master_enabled && ext.is_enabled;

                // Resolve installed extension in profile:
                // 1) cached loaded_id
                // 2) saved loaded_extension_ids[source_path]
                // 3) exact 32-char Chromium extension ID extracted from folder path
                // 4) fallback by case-insensitive display name
                std::string match_id;
                if (!ext.loaded_id.empty() && installed_by_id.count(ext.loaded_id)) {
                    match_id = ext.loaded_id;
                } else {
                    for (const auto& [k, v] : snap.loaded_extension_ids) {
                        if (iequals_ascii(k, ext.source_path) && installed_by_id.count(v)) {
                            match_id = v;
                            break;
                        }
                    }
                    if (match_id.empty()) {
                        std::string cid = ext.chrome_ext_id.empty()
                            ? BrowserScanner::extract_chrome_ext_id(ext.source_path)
                            : ext.chrome_ext_id;
                        if (!cid.empty() && installed_by_id.count(cid)) {
                            match_id = cid;
                        }
                    }
                    if (match_id.empty()) {
                        auto itn = id_by_name_lower.find(to_lower_ascii(ext.name));
                        if (itn != id_by_name_lower.end() && !installed_by_id[itn->second].claimed) {
                            match_id = itn->second;
                        }
                    }
                }

                if (!match_id.empty()) {
                    auto& ie = installed_by_id[match_id];
                    ie.claimed = true;
                    if (ext.loaded_id != match_id) {
                        ext.loaded_id = match_id;
                        snap.loaded_extension_ids[ext.source_path] = match_id;
                        matched_any_new_id = true;
                    }
                    ext.is_loaded = want_active;
                    ext.last_error.clear();

                    if (ie.is_enabled != want_active) {
                        barrier->any_changed.store(true);
                        barrier->remaining.fetch_add(1);
                        std::string src_path = ext.source_path;
                        ie.ptr->Enable(
                            want_active ? TRUE : FALSE,
                            make_ExtEnableHandler([this, alive, barrier, finish_one, src_path, want_active](HRESULT hr_en) -> HRESULT {
                                if (alive && alive->load() && barrier->seq == ext_sync_seq_) {
                                    if (FAILED(hr_en)) {
                                        barrier->failed.fetch_add(1);
                                        for (auto& e : all_extensions_) {
                                            if (iequals_ascii(e.source_path, src_path)) {
                                                e.is_loaded = false;
                                                e.last_error = "Не удалось переключить расширение";
                                            }
                                        }
                                    } else {
                                        for (auto& e : all_extensions_) {
                                            if (iequals_ascii(e.source_path, src_path)) {
                                                e.is_loaded = want_active;
                                                e.last_error.clear();
                                            }
                                        }
                                    }
                                }
                                finish_one();
                                return S_OK;
                            }));
                    }
                } else if (want_active) {
                    barrier->any_changed.store(true);
                    to_install.push_back({ext.source_path});
                } else {
                    ext.is_loaded = false;
                }
            }

            if (matched_any_new_id) {
                settings_.update(snap);
            }

            // Disable any unclaimed extensions still enabled in the profile
            for (auto& [sid, ie] : installed_by_id) {
                if (!ie.claimed && ie.is_enabled) {
                    barrier->any_changed.store(true);
                    barrier->remaining.fetch_add(1);
                    ie.ptr->Enable(
                        FALSE,
                        make_ExtEnableHandler([finish_one](HRESULT) -> HRESULT {
                            finish_one();
                            return S_OK;
                        }));
                }
                ie.ptr->Release();
                ie.ptr = nullptr;
            }

            // Stage & install only brand-new extensions on a background thread
            if (!to_install.empty()) {
                std::string staging_root = settings_.data_dir() + "\\ext_staging";
                barrier->remaining.fetch_add(static_cast<int>(to_install.size()));

                std::thread([this, alive, barrier, finish_one, staging_root, tasks = std::move(to_install)]() mutable {
                    struct StagedResult {
                        std::string source_path;
                        std::string staged_dir;
                        std::string error;
                        bool ok = false;
                    };
                    std::vector<StagedResult> results;
                    results.reserve(tasks.size());
                    for (const auto& t : tasks) {
                        StagedResult r;
                        r.source_path = t.source_path;
                        r.ok = BrowserScanner::stage_extension_clean(t.source_path, staging_root, r.staged_dir, r.error);
                        results.push_back(std::move(r));
                    }

                    post_ui([this, alive, barrier, finish_one, results = std::move(results)]() mutable {
                        if (!alive || !alive->load() || barrier->seq != ext_sync_seq_) {
                            for (size_t i = 0; i < results.size(); ++i) finish_one();
                            return;
                        }
                        for (const auto& r : results) {
                            if (!r.ok) {
                                barrier->failed.fetch_add(1);
                                for (auto& e : all_extensions_) {
                                    if (iequals_ascii(e.source_path, r.source_path)) {
                                        e.is_loaded = false;
                                        e.last_error = r.error;
                                    }
                                }
                                finish_one();
                                continue;
                            }
                            std::wstring wstaged = utf8_to_wide(r.staged_dir);
                            std::string src_path = r.source_path;
                            HRESULT hr_add = barrier->prof7->AddBrowserExtension(
                                wstaged.c_str(),
                                make_AddExtHandler([this, alive, barrier, finish_one, src_path](
                                    HRESULT hr_ext, ICoreWebView2BrowserExtension* loaded) -> HRESULT {
                                    if (alive && alive->load() && barrier->seq == ext_sync_seq_) {
                                        if (SUCCEEDED(hr_ext) && loaded) {
                                            LPWSTR id = nullptr;
                                            if (SUCCEEDED(loaded->get_Id(&id)) && id) {
                                                std::string sid = wide_to_utf8(id);
                                                CoTaskMemFree(id);
                                                auto s_now = settings_.snapshot();
                                                s_now.loaded_extension_ids[src_path] = sid;
                                                settings_.update(s_now);
                                                for (auto& e : all_extensions_) {
                                                    if (iequals_ascii(e.source_path, src_path)) {
                                                        e.is_loaded = true;
                                                        e.loaded_id = sid;
                                                        e.last_error.clear();
                                                    }
                                                }
                                            }
                                        } else {
                                            barrier->failed.fetch_add(1);
                                            for (auto& e : all_extensions_) {
                                                if (iequals_ascii(e.source_path, src_path)) {
                                                    e.is_loaded = false;
                                                    e.last_error = "Не удалось загрузить расширение";
                                                }
                                            }
                                        }
                                    }
                                    finish_one();
                                    return S_OK;
                                }));
                            if (FAILED(hr_add)) {
                                barrier->failed.fetch_add(1);
                                finish_one();
                            }
                        }
                    });
                }).detach();
            }

            // Release the +1 guard; if no async work was queued, completes immediately!
            finish_one();
            return S_OK;
        }));

    if (FAILED(hr)) {
        prof7->Release();
        if (on_done) on_done();
    }
}

void YtmEngine::remove_extension_from_profile(const std::string& loaded_id) {
    if (!wv_webview_ || loaded_id.empty()) return;
    ICoreWebView2_13* wv13 = nullptr;
    if (FAILED(wv_webview_->QueryInterface(IID_PPV_ARGS(&wv13))) || !wv13) return;
    ICoreWebView2Profile* prof = nullptr;
    if (SUCCEEDED(wv13->get_Profile(&prof)) && prof) {
        ICoreWebView2Profile7* prof7 = nullptr;
        if (SUCCEEDED(prof->QueryInterface(IID_PPV_ARGS(&prof7))) && prof7) {
            auto alive = alive_token_;
            prof7->GetBrowserExtensions(
                make_GetExtsHandler([alive, loaded_id](HRESULT hr, ICoreWebView2BrowserExtensionList* list) -> HRESULT {
                    if (!alive || !alive->load() || FAILED(hr) || !list) return S_OK;
                    UINT32 count = 0;
                    list->get_Count(&count);
                    for (UINT32 i = 0; i < count; ++i) {
                        ICoreWebView2BrowserExtension* be = nullptr;
                        if (SUCCEEDED(list->GetValueAtIndex(i, &be)) && be) {
                            LPWSTR wid = nullptr;
                            if (SUCCEEDED(be->get_Id(&wid)) && wid) {
                                std::string sid = wide_to_utf8(wid);
                                CoTaskMemFree(wid);
                                if (sid == loaded_id) {
                                    be->Remove(make_ExtRemoveHandler([](HRESULT) -> HRESULT { return S_OK; }));
                                }
                            }
                            be->Release();
                        }
                    }
                    return S_OK;
                }));
            prof7->Release();
        }
        prof->Release();
    }
    wv13->Release();
}

void YtmEngine::run_js(const std::string& js) {
    if (!wv_webview_) return;
    std::wstring wjs = utf8_to_wide(js);
    wv_webview_->ExecuteScript(wjs.c_str(), nullptr);
}

void YtmEngine::navigate_url(const std::string& url) {
    if (!wv_webview_) return;
    std::wstring wurl = utf8_to_wide(url);
    wv_webview_->Navigate(wurl.c_str());
}

void YtmEngine::handle_web_message(const std::string& json_str) {
    JsonValue root;
    if (!json_parse(json_str, root) || !root.is_object()) return;
    std::string msg_type = root.get_string("type");

    if (msg_type == "searchResults") {
        std::vector<std::string> thumbs_to_fetch;
        {
            std::lock_guard<std::mutex> lk(state_mtx_);
            state_.is_searching = false;
            state_.search_results.clear();
            if (const auto* sr = root.get("results"); sr && sr->is_array()) {
                for (const auto& item : sr->as_array()) {
                    if (!item.is_object()) continue;
                    TrackItem ti;
                    ti.index = item.get_int("index", static_cast<int>(state_.search_results.size()));
                    ti.title = item.get_string("title");
                    ti.artist = item.get_string("artist");
                    ti.duration = item.get_string("duration");
                    ti.thumbnail_url = item.get_string("thumbnailUrl");
                    ti.source = "search";
                    ti.item_type = item.get_string("itemType", "track");
                    ti.url = item.get_string("url");
                    ti.video_id = item.get_string("videoId");
                    if (!ti.thumbnail_url.empty() && thumbs_to_fetch.size() < 15) {
                        thumbs_to_fetch.push_back(ti.thumbnail_url);
                    }
                    state_.search_results.push_back(std::move(ti));
                }
            }
            state_.list_revision++;
            state_.state_revision++;
        }
        for (const auto& u : thumbs_to_fetch) artwork_.get_or_fetch(u);
        notify_ui();
        return;
    }

    if (msg_type == "playlistTracks") {
        std::string pid = root.get_string("playlistId");
        std::vector<std::string> thumbs_to_fetch;
        {
            std::lock_guard<std::mutex> lk(state_mtx_);
            if (pid == state_.browsing_playlist_id || state_.browsing_playlist_id.empty()) {
                state_.is_loading_playlist_tracks = false;
                state_.playlist_tracks.clear();
                if (const auto* arr = root.get("tracks"); arr && arr->is_array()) {
                    for (const auto& item : arr->as_array()) {
                        if (!item.is_object()) continue;
                        TrackItem ti;
                        ti.index = item.get_int("index", static_cast<int>(state_.playlist_tracks.size()));
                        ti.title = item.get_string("title");
                        ti.artist = item.get_string("artist");
                        ti.duration = item.get_string("duration");
                        ti.thumbnail_url = item.get_string("thumbnailUrl");
                        ti.source = "playlist";
                        ti.item_type = "track";
                        ti.url = item.get_string("url");
                        ti.video_id = item.get_string("videoId");
                        if (!ti.thumbnail_url.empty() && thumbs_to_fetch.size() < 15) {
                            thumbs_to_fetch.push_back(ti.thumbnail_url);
                        }
                        state_.playlist_tracks.push_back(std::move(ti));
                    }
                }
                state_.list_revision++;
                state_.state_revision++;
            }
        }
        for (const auto& u : thumbs_to_fetch) artwork_.get_or_fetch(u);
        notify_ui();
        return;
    }

    if (msg_type == "queueAction") {
        bool ok = root.get_bool("ok", true);
        std::string msg = root.get_string("message");
        if (!msg.empty()) set_toast(msg, ok ? 1 : 2);
        return;
    }

    if (msg_type != "state") return;

    uint64_t now = GetTickCount64();
    std::string artwork_to_fetch;
    std::vector<std::string> list_thumbs;
    bool signed_in_flag = false;

    {
        std::lock_guard<std::mutex> lk(state_mtx_);
        state_.is_ready = true;
        state_.is_loaded = root.get_bool("isLoaded", true);
        state_.is_signed_in = root.get_bool("isSignedIn", false);
        signed_in_flag = state_.is_signed_in;

        state_.title = root.get_string("title", "YouTube Music");
        state_.artist = root.get_string("artist", "Выберите плейлист или войдите в аккаунт");
        state_.album = root.get_string("album", "");
        std::string art = upgrade_artwork_url(root.get_string("artworkUrl", ""), 226);
        if (art != state_.artwork_url) {
            state_.artwork_url = art;
            artwork_to_fetch = art;
        }

        state_.is_playing = root.get_bool("isPlaying", false);
        state_.status_text = state_.is_playing ? "Воспроизведение"
                           : (state_.has_active_track() ? "На паузе" : "Готово к воспроизведению");
        state_.error_text.clear();

        if (now >= lock_seek_until_) state_.current_time = root.get_double("currentTime", 0.0);
        state_.duration = root.get_double("duration", 0.0);

        if (now >= lock_vol_until_) {
            state_.volume = std::clamp(root.get_int("volume", state_.volume), 0, 100);
            state_.is_muted = root.get_bool("isMuted", false);
        }

        if (now >= lock_like_until_) {
            std::string ls = root.get_string("likeStatus", "INDIFFERENT");
            if (ls == "LIKE") state_.like_status = LikeStatus::Like;
            else if (ls == "DISLIKE") state_.like_status = LikeStatus::Dislike;
            else state_.like_status = LikeStatus::Indifferent;
        }

        std::string rm = root.get_string("repeatMode", "NONE");
        if (rm == "ALL") state_.repeat_mode = RepeatMode::All;
        else if (rm == "ONE") state_.repeat_mode = RepeatMode::One;
        else state_.repeat_mode = RepeatMode::None;

        state_.is_shuffled = root.get_bool("isShuffled", false);
        state_.current_url = root.get_string("currentUrl", "");
        state_.playlist_id = root.get_string("playlistId", "");
        state_.video_id = root.get_string("videoId", "");

        if (root.get_bool("hasLists", false)) {
            if (const auto* q = root.get("queue"); q && q->is_array()) {
                state_.queue.clear();
                for (const auto& item : q->as_array()) {
                    if (!item.is_object()) continue;
                    TrackItem ti;
                    ti.index = item.get_int("index", static_cast<int>(state_.queue.size()));
                    ti.title = item.get_string("title");
                    ti.artist = item.get_string("artist");
                    ti.duration = item.get_string("duration");
                    ti.thumbnail_url = item.get_string("thumbnailUrl");
                    ti.is_selected = item.get_bool("isSelected", false);
                    ti.source = item.get_string("source", "queue");
                    ti.item_type = item.get_string("itemType", "track");
                    ti.url = item.get_string("url");
                    ti.video_id = item.get_string("videoId");
                    if (!ti.thumbnail_url.empty() && state_.queue.size() < 12) {
                        list_thumbs.push_back(ti.thumbnail_url);
                    }
                    state_.queue.push_back(std::move(ti));
                }
            }
            if (const auto* pls = root.get("playlists"); pls && pls->is_array()) {
                if (!pls->as_array().empty() || !state_.is_signed_in) {
                    state_.account_playlists.clear();
                    for (const auto& p : pls->as_array()) {
                        if (!p.is_object()) continue;
                        PlaylistItem pi;
                        pi.id = p.get_string("id");
                        pi.title = p.get_string("title");
                        pi.subtitle = p.get_string("subtitle", "Плейлист YouTube Music");
                        pi.url = p.get_string("url");
                        pi.thumbnail_url = p.get_string("thumbnailUrl");
                        pi.badge = p.get_string("badge", "playlist");
                        if (!pi.id.empty() && !pi.url.empty()) {
                            if (!pi.thumbnail_url.empty() && state_.account_playlists.size() < 12) {
                                list_thumbs.push_back(pi.thumbnail_url);
                            }
                            state_.account_playlists.push_back(std::move(pi));
                        }
                    }
                }
            }
            if (const auto* sr = root.get("searchResults"); sr && sr->is_array()) {
                if (!sr->as_array().empty()) {
                    state_.is_searching = false;
                    state_.search_results.clear();
                    for (const auto& item : sr->as_array()) {
                        if (!item.is_object()) continue;
                        TrackItem ti;
                        ti.index = item.get_int("index", static_cast<int>(state_.search_results.size()));
                        ti.title = item.get_string("title");
                        ti.artist = item.get_string("artist");
                        ti.duration = item.get_string("duration");
                        ti.thumbnail_url = item.get_string("thumbnailUrl");
                        ti.source = "search";
                        ti.item_type = item.get_string("itemType", "track");
                        ti.url = item.get_string("url");
                        if (!ti.thumbnail_url.empty() && state_.search_results.size() < 15) {
                            list_thumbs.push_back(ti.thumbnail_url);
                        }
                        state_.search_results.push_back(std::move(ti));
                    }
                }
            }
            state_.list_revision++;
        }
        state_.state_revision++;
    }

    if (signed_in_flag) settings_.set_has_signed_in(true);
    if (!artwork_to_fetch.empty()) artwork_.get_or_fetch(artwork_to_fetch);
    for (const auto& u : list_thumbs) artwork_.get_or_fetch(u);
    notify_ui();
}

void YtmEngine::rescan_browsers_and_extensions() {
    auto snap = settings_.snapshot();
    browsers_ = BrowserScanner::detect_browsers();
    all_extensions_ = BrowserScanner::scan_extensions(
        browsers_, snap.custom_extension_folders, snap.enabled_extension_paths, snap.loaded_extension_ids);

    for (auto& b : browsers_) {
        int cnt = 0;
        for (const auto& e : all_extensions_) {
            if (e.browser_id == b.id) ++cnt;
        }
        b.extension_count = cnt;
    }

    // Auto-select the user's system default browser if none selected yet (or legacy "embedded")
    bool found_selected = false;
    if (!snap.selected_browser_id.empty() && snap.selected_browser_id != "embedded") {
        for (const auto& b : browsers_) {
            if (b.id == snap.selected_browser_id) {
                found_selected = true;
                break;
            }
        }
    }
    if (!found_selected && !browsers_.empty()) {
        // browsers_[0] is guaranteed to be the system default browser when detected
        snap.selected_browser_id = browsers_[0].id;
        snap.selected_browser_path = browsers_[0].exe_path;
        settings_.update(snap);
        if (browsers_[0].is_chromium) ext_filter_browser_id_ = browsers_[0].id;
        else ext_filter_browser_id_.clear();
    } else if (ext_filter_browser_id_.empty()) {
        if (const BrowserInfo* sel = selected_browser_info(); sel && sel->is_chromium) {
            ext_filter_browser_id_ = sel->id;
        }
    }

    rebuild_filtered_extensions();
    apply_selected_browser_to_webview(false);
    layout_panel();
}

void YtmEngine::rebuild_filtered_extensions() {
    filtered_ext_indices_.clear();
    for (size_t i = 0; i < all_extensions_.size(); ++i) {
        const auto& e = all_extensions_[i];
        if (!ext_filter_browser_id_.empty() && !e.is_custom && e.browser_id != ext_filter_browser_id_) {
            continue;
        }
        filtered_ext_indices_.push_back(static_cast<int>(i));
    }
}

const BrowserInfo* YtmEngine::selected_browser_info() const {
    if (browsers_.empty()) return nullptr;
    auto snap = settings_.snapshot();
    for (const auto& b : browsers_) {
        if (b.id == snap.selected_browser_id) return &b;
    }
    return &browsers_[0];
}

void YtmEngine::apply_selected_browser_to_webview(bool reload_if_changed) {
    if (!wv_webview_ || default_webview_ua_.empty()) return;
    const BrowserInfo* sel = selected_browser_info();
    if (!sel) return;

    // Derive a clean Chromium-compatible User-Agent from WebView2's live UA so Google Sign-In
    // and YouTube Music stay 100% compatible while switching browser identity in-place.
    std::string base_chrome_ua = default_webview_ua_;
    if (size_t pos = base_chrome_ua.find(" Edg/"); pos != std::string::npos) {
        base_chrome_ua.erase(pos);
    }

    std::string target_ua = base_chrome_ua;
    if (sel->id == "edge") {
        target_ua = default_webview_ua_;
    } else if (sel->id == "yandex") {
        target_ua = base_chrome_ua + " YaBrowser/25.2.0.0 Yowser/2.5";
    } else if (sel->id == "opera" || sel->id == "operagx") {
        target_ua = base_chrome_ua + " OPR/116.0.0.0";
    } else if (sel->id == "vivaldi") {
        target_ua = base_chrome_ua + " Vivaldi/7.1";
    }
    // chrome, brave, chromium, arc, zen, firefox, etc. use clean base_chrome_ua so
    // WebView2 Client Hints & Google OAuth never reject the session.

    if (target_ua == active_webview_ua_) return;

    ICoreWebView2Settings* st = nullptr;
    if (SUCCEEDED(wv_webview_->get_Settings(&st)) && st) {
        ICoreWebView2Settings2* st2 = nullptr;
        if (SUCCEEDED(st->QueryInterface(IID_PPV_ARGS(&st2))) && st2) {
            std::wstring wua = utf8_to_wide(target_ua);
            if (SUCCEEDED(st2->put_UserAgent(wua.c_str()))) {
                active_webview_ua_ = target_ua;
                if (reload_if_changed) {
                    wv_webview_->Reload();
                }
            }
            st2->Release();
        }
        st->Release();
    }
}

void YtmEngine::on_add_extension_folder() {
    suppress_auto_dismiss_ = true;
    IFileOpenDialog* dlg = nullptr;
    if (SUCCEEDED(CoCreateInstance(CLSID_FileOpenDialog, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&dlg))) && dlg) {
        DWORD opts = 0;
        dlg->GetOptions(&opts);
        dlg->SetOptions(opts | FOS_PICKFOLDERS | FOS_FORCEFILESYSTEM);
        dlg->SetTitle(L"Выберите папку распакованного расширения (с manifest.json)");
        if (SUCCEEDED(dlg->Show(panel_hwnd_))) {
            IShellItem* item = nullptr;
            if (SUCCEEDED(dlg->GetResult(&item)) && item) {
                PWSTR path = nullptr;
                if (SUCCEEDED(item->GetDisplayName(SIGDN_FILESYSPATH, &path)) && path) {
                    std::string folder = wide_to_utf8(path);
                    CoTaskMemFree(path);

                    ExtensionInfo info;
                    std::string err;
                    if (BrowserScanner::validate_extension_folder(folder, info, err)) {
                        auto s = settings_.snapshot();
                        s.custom_extension_folders.push_back(folder);
                        s.enabled_extension_paths.push_back(folder);
                        settings_.update(s);
                        ext_status_text_ = "Добавлено расширение: " + info.name + ". Нажмите «Применить».";
                        rescan_browsers_and_extensions();
                    } else {
                        ext_status_text_ = "Ошибка: " + err;
                    }
                    InvalidateRect(panel_hwnd_, nullptr, FALSE);
                }
                item->Release();
            }
        }
        dlg->Release();
    }
    suppress_auto_dismiss_ = false;
    ensure_topmost_above_overlay();
}

void YtmEngine::on_toggle_extension_at(int all_idx) {
    if (all_idx < 0 || all_idx >= static_cast<int>(all_extensions_.size())) return;
    auto& ext = all_extensions_[all_idx];
    ext.is_enabled = !ext.is_enabled;

    auto s = settings_.snapshot();
    s.enabled_extension_paths.erase(
        std::remove_if(s.enabled_extension_paths.begin(), s.enabled_extension_paths.end(),
                       [&](const std::string& p) { return iequals_ascii(p, ext.source_path); }),
        s.enabled_extension_paths.end());
    if (ext.is_enabled) s.enabled_extension_paths.push_back(ext.source_path);
    settings_.update(s);

    ext_status_text_ = ext.is_enabled
        ? ("Включено: " + ext.name + ". Нажмите «Применить».")
        : ("Отключено: " + ext.name + ".");
    layout_panel();
}

void YtmEngine::on_open_extension_ui_at(int all_idx) {
    if (all_idx < 0 || all_idx >= static_cast<int>(all_extensions_.size())) return;
    const auto& ext = all_extensions_[all_idx];
    if (!ext.is_enabled || !ext.is_loaded || ext.loaded_id.empty()) {
        ext_status_text_ = "Сначала включите расширение, активируйте тумблер «Расширения» и нажмите «Применить».";
        InvalidateRect(panel_hwnd_, nullptr, FALSE);
        return;
    }
    if (!ext.has_ui_page()) {
        ext_status_text_ = "У этого расширения нет popup-окна или страницы настроек.";
        InvalidateRect(panel_hwnd_, nullptr, FALSE);
        return;
    }
    open_extension_popup_window(ext);
}

void YtmEngine::on_remove_extension_at(int all_idx) {
    if (all_idx < 0 || all_idx >= static_cast<int>(all_extensions_.size())) return;
    const auto& ext = all_extensions_[all_idx];
    if (!ext.is_custom) return;

    auto s = settings_.snapshot();
    auto rem = [&](std::vector<std::string>& v) {
        v.erase(std::remove_if(v.begin(), v.end(), [&](const std::string& p) {
            return iequals_ascii(p, ext.source_path);
        }), v.end());
    };
    std::string removed_loaded_id = ext.loaded_id;
    rem(s.custom_extension_folders);
    rem(s.enabled_extension_paths);
    s.loaded_extension_ids.erase(ext.source_path);
    settings_.update(s);
    if (!removed_loaded_id.empty()) {
        remove_extension_from_profile(removed_loaded_id);
    }
    ext_status_text_ = "Пользовательская папка расширения удалена.";
    rescan_browsers_and_extensions();
}

void YtmEngine::open_extension_popup_window(const ExtensionInfo& ext) {
    if (!wv_env_) return;
    HINSTANCE hinst = dll_hinstance();
    WNDCLASSEXW wc{};
    wc.cbSize = sizeof(wc);
    wc.lpfnWndProc = popup_wnd_proc;
    wc.hInstance = hinst;
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wc.hbrBackground = brush_bg_;
    wc.lpszClassName = kClsPopup;
    RegisterClassExW(&wc);

    RECT prc{};
    GetWindowRect(panel_hwnd_, &prc);
    int pw = 440, ph = 580;
    int px = prc.left + ((prc.right - prc.left) - pw) / 2;
    int py = prc.top + ((prc.bottom - prc.top) - ph) / 2;

    auto* pop = new ExtPopup();
    std::wstring title = utf8_to_wide(ext.name + " — Расширение");
    pop->hwnd = CreateWindowExW(
        WS_EX_TOOLWINDOW | WS_EX_TOPMOST,
        kClsPopup, title.c_str(),
        WS_POPUP | WS_CAPTION | WS_SYSMENU | WS_THICKFRAME | WS_CLIPCHILDREN,
        px, py, pw, ph, panel_hwnd_, nullptr, hinst, this);

    if (!pop->hwnd) {
        delete pop;
        return;
    }
    SetPropW(pop->hwnd, L"YtmExtPopupPtr", pop);
    apply_dark_window_style(pop->hwnd, true);
    SetWindowPos(pop->hwnd, HWND_TOPMOST, px, py, pw, ph, SWP_SHOWWINDOW);
    ShowWindow(pop->hwnd, SW_SHOW);
    BringWindowToTop(pop->hwnd);
    SetForegroundWindow(pop->hwnd);
    ext_popups_.push_back(pop);

    std::string page = ext.preferred_ui_page();
    while (!page.empty() && (page.front() == '/' || page.front() == '\\')) page.erase(page.begin());
    std::string ext_url = "chrome-extension://" + ext.loaded_id + "/" + page;

    auto alive = alive_token_;
    wv_env_->CreateCoreWebView2Controller(
        pop->hwnd,
        make_CtrlHandler([alive, pop, ext_url](HRESULT hr, ICoreWebView2Controller* ctrl) -> HRESULT {
            if (!alive || !alive->load() || FAILED(hr) || !ctrl || !IsWindow(pop->hwnd)) {
                if (ctrl) ctrl->Close();
                return S_OK;
            }
            pop->controller = ctrl;
            pop->controller->AddRef();
            ICoreWebView2Controller2* c2 = nullptr;
            if (SUCCEEDED(ctrl->QueryInterface(IID_PPV_ARGS(&c2))) && c2) {
                c2->put_DefaultBackgroundColor({255, 14, 16, 22});
                c2->Release();
            }
            RECT rc{};
            GetClientRect(pop->hwnd, &rc);
            pop->controller->put_Bounds(rc);
            pop->controller->put_IsVisible(TRUE);
            pop->controller->get_CoreWebView2(&pop->webview);
            if (pop->webview) {
                std::wstring wu = utf8_to_wide(ext_url);
                pop->webview->Navigate(wu.c_str());
            }
            return S_OK;
        }));
}

void YtmEngine::close_all_extension_popups() {
    auto list = ext_popups_;
    ext_popups_.clear();
    for (auto* p : list) {
        if (p->controller) { p->controller->Close(); p->controller->Release(); p->controller = nullptr; }
        if (p->webview) { p->webview->Release(); p->webview = nullptr; }
        if (p->hwnd && IsWindow(p->hwnd)) DestroyWindow(p->hwnd);
        delete p;
    }
}

void YtmEngine::create_add_playlist_dialog() {
    if (add_pl_hwnd_ && IsWindow(add_pl_hwnd_)) {
        SetWindowPos(add_pl_hwnd_, HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_SHOWWINDOW);
        SetForegroundWindow(add_pl_hwnd_);
        return;
    }
    HINSTANCE hinst = dll_hinstance();
    WNDCLASSEXW wc{};
    wc.cbSize = sizeof(wc);
    wc.lpfnWndProc = add_pl_wnd_proc;
    wc.hInstance = hinst;
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wc.hbrBackground = brush_card_;
    wc.lpszClassName = kClsAddPlaylist;
    RegisterClassExW(&wc);

    RECT wa{};
    SystemParametersInfoW(SPI_GETWORKAREA, 0, &wa, 0);
    int w = 450, h = 216;
    int x = wa.left + (wa.right - wa.left - w) / 2;
    int y = wa.top + (wa.bottom - wa.top - h) / 2;

    add_pl_hwnd_ = CreateWindowExW(
        WS_EX_TOOLWINDOW | WS_EX_TOPMOST, kClsAddPlaylist, L"Добавить плейлист YouTube Music",
        WS_POPUP | WS_CAPTION | WS_SYSMENU, x, y, w, h,
        nullptr, nullptr, hinst, this);
    if (!add_pl_hwnd_) return;
    apply_dark_window_style(add_pl_hwnd_, true);

    HWND l1 = CreateWindowExW(0, L"STATIC", L"Ссылка music.youtube.com/playlist?list=... или ID:",
                              WS_CHILD | WS_VISIBLE, 18, 14, 404, 20, add_pl_hwnd_, nullptr, nullptr, nullptr);
    HWND e1 = CreateWindowExW(WS_EX_CLIENTEDGE, L"EDIT", L"",
                              WS_CHILD | WS_VISIBLE | WS_TABSTOP | ES_AUTOHSCROLL,
                              18, 36, 404, 28, add_pl_hwnd_, reinterpret_cast<HMENU>(ID_PL_EDIT_URL), nullptr, nullptr);
    HWND l2 = CreateWindowExW(0, L"STATIC", L"Название плейлиста (необязательно):",
                              WS_CHILD | WS_VISIBLE, 18, 72, 404, 20, add_pl_hwnd_, nullptr, nullptr, nullptr);
    HWND e2 = CreateWindowExW(WS_EX_CLIENTEDGE, L"EDIT", L"",
                              WS_CHILD | WS_VISIBLE | WS_TABSTOP | ES_AUTOHSCROLL,
                              18, 94, 404, 28, add_pl_hwnd_, reinterpret_cast<HMENU>(ID_PL_EDIT_TITLE), nullptr, nullptr);
    HWND err = CreateWindowExW(0, L"STATIC", L"",
                               WS_CHILD | WS_VISIBLE, 18, 126, 404, 18, add_pl_hwnd_,
                               reinterpret_cast<HMENU>(ID_PL_STATIC_ERR), nullptr, nullptr);
    HWND b_cancel = CreateWindowExW(0, L"BUTTON", L"Отмена",
                                    WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_PUSHBUTTON,
                                    224, 148, 92, 30, add_pl_hwnd_, reinterpret_cast<HMENU>(ID_PL_BTN_CANCEL), nullptr, nullptr);
    HWND b_ok = CreateWindowExW(0, L"BUTTON", L"Добавить",
                                WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_DEFPUSHBUTTON,
                                324, 148, 98, 30, add_pl_hwnd_, reinterpret_cast<HMENU>(ID_PL_BTN_OK), nullptr, nullptr);

    for (HWND c : {l1, e1, l2, e2, err, b_cancel, b_ok}) {
        SendMessageW(c, WM_SETFONT, reinterpret_cast<WPARAM>(font_ui_), TRUE);
        set_ctrl_dark(c);
    }

    SetWindowPos(add_pl_hwnd_, HWND_TOPMOST, x, y, w, h, SWP_SHOWWINDOW);
    ShowWindow(add_pl_hwnd_, SW_SHOW);
    BringWindowToTop(add_pl_hwnd_);
    SetForegroundWindow(add_pl_hwnd_);
    SetFocus(e1);
}

void YtmEngine::create_add_track_dialog() {
    if (add_track_hwnd_ && IsWindow(add_track_hwnd_)) {
        SetWindowPos(add_track_hwnd_, HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_SHOWWINDOW);
        SetForegroundWindow(add_track_hwnd_);
        return;
    }
    HINSTANCE hinst = dll_hinstance();
    WNDCLASSEXW wc{};
    wc.cbSize = sizeof(wc);
    wc.lpfnWndProc = add_track_wnd_proc;
    wc.hInstance = hinst;
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wc.hbrBackground = brush_card_;
    wc.lpszClassName = kClsAddTrack;
    RegisterClassExW(&wc);

    RECT wa{};
    SystemParametersInfoW(SPI_GETWORKAREA, 0, &wa, 0);
    int w = 476, h = 178;
    int x = wa.left + (wa.right - wa.left - w) / 2;
    int y = wa.top + (wa.bottom - wa.top - h) / 2;

    add_track_hwnd_ = CreateWindowExW(
        WS_EX_TOOLWINDOW | WS_EX_TOPMOST, kClsAddTrack, L"Трек / YouTube видео по ссылке",
        WS_POPUP | WS_CAPTION | WS_SYSMENU, x, y, w, h,
        nullptr, nullptr, hinst, this);
    if (!add_track_hwnd_) return;
    apply_dark_window_style(add_track_hwnd_, true);

    HWND l1 = CreateWindowExW(0, L"STATIC",
                              L"Ссылка на трек YouTube Music или музыкальное видео YouTube:",
                              WS_CHILD | WS_VISIBLE, 18, 14, 430, 20, add_track_hwnd_, nullptr, nullptr, nullptr);
    HWND e1 = CreateWindowExW(WS_EX_CLIENTEDGE, L"EDIT", L"",
                              WS_CHILD | WS_VISIBLE | WS_TABSTOP | ES_AUTOHSCROLL,
                              18, 38, 430, 28, add_track_hwnd_, reinterpret_cast<HMENU>(ID_TRK_EDIT_URL), nullptr, nullptr);
    HWND err = CreateWindowExW(0, L"STATIC", L"Поддерживаются youtube.com/watch?v=..., youtu.be/..., shorts/..., music.youtube.com",
                               WS_CHILD | WS_VISIBLE, 18, 72, 430, 20, add_track_hwnd_,
                               reinterpret_cast<HMENU>(ID_TRK_STATIC_ERR), nullptr, nullptr);

    HWND b_cancel = CreateWindowExW(0, L"BUTTON", L"Отмена",
                                    WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_PUSHBUTTON,
                                    18, 102, 92, 30, add_track_hwnd_, reinterpret_cast<HMENU>(ID_TRK_BTN_CANCEL), nullptr, nullptr);
    HWND b_play = CreateWindowExW(0, L"BUTTON", L"Включить сейчас",
                                  WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_PUSHBUTTON,
                                  192, 102, 134, 30, add_track_hwnd_, reinterpret_cast<HMENU>(ID_TRK_BTN_PLAY), nullptr, nullptr);
    HWND b_queue = CreateWindowExW(0, L"BUTTON", L"В очередь",
                                   WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_DEFPUSHBUTTON,
                                   334, 102, 114, 30, add_track_hwnd_, reinterpret_cast<HMENU>(ID_TRK_BTN_QUEUE), nullptr, nullptr);

    for (HWND c : {l1, e1, err, b_cancel, b_play, b_queue}) {
        SendMessageW(c, WM_SETFONT, reinterpret_cast<WPARAM>(font_ui_), TRUE);
        set_ctrl_dark(c);
    }

    SetWindowPos(add_track_hwnd_, HWND_TOPMOST, x, y, w, h, SWP_SHOWWINDOW);
    ShowWindow(add_track_hwnd_, SW_SHOW);
    BringWindowToTop(add_track_hwnd_);
    SetForegroundWindow(add_track_hwnd_);
    SetFocus(e1);
}

void YtmEngine::create_search_dialog() {
    if (search_hwnd_ && IsWindow(search_hwnd_)) {
        SetWindowPos(search_hwnd_, HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_SHOWWINDOW);
        SetForegroundWindow(search_hwnd_);
        return;
    }
    HINSTANCE hinst = dll_hinstance();
    WNDCLASSEXW wc{};
    wc.cbSize = sizeof(wc);
    wc.lpfnWndProc = search_wnd_proc;
    wc.hInstance = hinst;
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wc.hbrBackground = brush_card_;
    wc.lpszClassName = kClsSearch;
    RegisterClassExW(&wc);

    RECT wa{};
    SystemParametersInfoW(SPI_GETWORKAREA, 0, &wa, 0);
    int w = 450, h = 152;
    int x = wa.left + (wa.right - wa.left - w) / 2;
    int y = wa.top + (wa.bottom - wa.top - h) / 2;

    search_hwnd_ = CreateWindowExW(
        WS_EX_TOOLWINDOW | WS_EX_TOPMOST, kClsSearch, L"Поиск YouTube Music",
        WS_POPUP | WS_CAPTION | WS_SYSMENU, x, y, w, h,
        nullptr, nullptr, hinst, this);
    if (!search_hwnd_) return;
    apply_dark_window_style(search_hwnd_, true);

    std::wstring prev_q = utf8_to_wide(state_snapshot().last_search_query);
    HWND l1 = CreateWindowExW(0, L"STATIC", L"Треки, исполнители или плейлисты:",
                              WS_CHILD | WS_VISIBLE, 18, 14, 404, 20, search_hwnd_, nullptr, nullptr, nullptr);
    HWND e1 = CreateWindowExW(WS_EX_CLIENTEDGE, L"EDIT", prev_q.c_str(),
                              WS_CHILD | WS_VISIBLE | WS_TABSTOP | ES_AUTOHSCROLL,
                              18, 38, 404, 28, search_hwnd_, reinterpret_cast<HMENU>(ID_SRCH_EDIT), nullptr, nullptr);
    HWND b_clr = CreateWindowExW(0, L"BUTTON", L"Очистить",
                                 WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_PUSHBUTTON,
                                 18, 78, 92, 30, search_hwnd_, reinterpret_cast<HMENU>(ID_SRCH_BTN_CLEAR), nullptr, nullptr);
    HWND b_cancel = CreateWindowExW(0, L"BUTTON", L"Отмена",
                                    WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_PUSHBUTTON,
                                    224, 78, 92, 30, search_hwnd_, reinterpret_cast<HMENU>(ID_SRCH_BTN_CANCEL), nullptr, nullptr);
    HWND b_go = CreateWindowExW(0, L"BUTTON", L"Найти",
                                WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_DEFPUSHBUTTON,
                                324, 78, 98, 30, search_hwnd_, reinterpret_cast<HMENU>(ID_SRCH_BTN_GO), nullptr, nullptr);

    for (HWND c : {l1, e1, b_clr, b_cancel, b_go}) {
        SendMessageW(c, WM_SETFONT, reinterpret_cast<WPARAM>(font_ui_), TRUE);
        set_ctrl_dark(c);
    }

    SetWindowPos(search_hwnd_, HWND_TOPMOST, x, y, w, h, SWP_SHOWWINDOW);
    ShowWindow(search_hwnd_, SW_SHOW);
    BringWindowToTop(search_hwnd_);
    SetForegroundWindow(search_hwnd_);
    SetFocus(e1);
}

LRESULT CALLBACK YtmEngine::panel_wnd_proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    YtmEngine* self = reinterpret_cast<YtmEngine*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    if (msg == WM_NCCREATE) {
        auto* cs = reinterpret_cast<CREATESTRUCTW*>(lp);
        self = static_cast<YtmEngine*>(cs->lpCreateParams);
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self));
        return DefWindowProcW(hwnd, msg, wp, lp);
    }
    if (!self) return DefWindowProcW(hwnd, msg, wp, lp);

    switch (msg) {
        case WM_YTM_SHUTDOWN:
            self->shutdown_on_ui_thread();
            return 0;
        case WM_YTM_EXEC: {
            auto* fn = reinterpret_cast<std::function<void()>*>(lp);
            if (fn) { (*fn)(); delete fn; }
            return 0;
        }
        case WM_YTM_WHEEL: {
            if (self->on_wheel_fn_) {
                self->on_wheel_fn_(static_cast<short>(wp));
            }
            return 0;
        }
        case WM_YTM_DROP_SYNC: {
            int mx = static_cast<short>(LOWORD(lp));
            int my = static_cast<short>(HIWORD(lp));
            self->sync_drop_target_window(wp != 0, mx, my);
            return 0;
        }
        case WM_WINDOWPOSCHANGING: {
            if (IsWindowVisible(hwnd)) {
                auto* wp_info = reinterpret_cast<WINDOWPOS*>(lp);
                if (wp_info && !(wp_info->flags & SWP_NOZORDER)) {
                    if (wp_info->hwndInsertAfter != HWND_TOPMOST &&
                        !self->is_our_child_window(wp_info->hwndInsertAfter)) {
                        wp_info->hwndInsertAfter = HWND_TOPMOST;
                    }
                }
            }
            return 0;
        }
        case WM_TIMER:
            if (wp == TIMER_ZORDER_GUARD) {
                KillTimer(hwnd, TIMER_ZORDER_GUARD);
                self->force_foreground_topmost(hwnd);
            } else if (wp == TIMER_DROP_HIDE) {
                KillTimer(hwnd, TIMER_DROP_HIDE);
                if (!self->external_drag_active_.load()) {
                    if (self->drop_target_hwnd_ && IsWindowVisible(self->drop_target_hwnd_)) {
                        ShowWindow(self->drop_target_hwnd_, SW_HIDE);
                    }
                    self->drop_target_visible_.store(false);
                    self->set_drop_hovered(false);
                }
            }
            return 0;

        case WM_MOVE:
            self->close_dropdown();
            if (self->wv_controller_) self->wv_controller_->NotifyParentWindowPositionChanged();
            return 0;

        case WM_SIZE:
            self->close_dropdown();
            self->layout_panel();
            return 0;

        case WM_ERASEBKGND:
            return 1;

        case WM_NCHITTEST: {
            POINT pt{static_cast<short>(LOWORD(lp)), static_cast<short>(HIWORD(lp))};
            ScreenToClient(hwnd, &pt);
            if (pt.y >= 0 && pt.y < 56) {
                for (const auto& b : self->panel_buttons_) {
                    if (PtInRect(&b.rc, pt)) return HTCLIENT;
                }
                return HTCAPTION;
            }
            return HTCLIENT;
        }

        case WM_MOUSEWHEEL: {
            if (self->tools_bar_open_ && self->ext_drawer_open_) {
                short delta = GET_WHEEL_DELTA_WPARAM(wp);
                if (delta > 0) self->ext_scroll_offset_ = std::max(0, self->ext_scroll_offset_ - 1);
                else if (delta < 0) self->ext_scroll_offset_++;
                self->layout_panel();
                return 0;
            }
            break;
        }

        case WM_MOUSEMOVE: {
            if (!self->tracking_mouse_) {
                TRACKMOUSEEVENT tme{sizeof(tme), TME_LEAVE, hwnd, 0};
                TrackMouseEvent(&tme);
                self->tracking_mouse_ = true;
            }
            POINT pt{static_cast<short>(LOWORD(lp)), static_cast<short>(HIWORD(lp))};
            int hov = -1;
            for (int i = 0; i < static_cast<int>(self->panel_buttons_.size()); ++i) {
                if (self->panel_buttons_[i].enabled && PtInRect(&self->panel_buttons_[i].rc, pt)) {
                    hov = i;
                    break;
                }
            }
            if (hov != self->hovered_btn_idx_) {
                self->hovered_btn_idx_ = hov;
                InvalidateRect(hwnd, nullptr, FALSE);
            }
            SetCursor(LoadCursorW(nullptr, hov >= 0 ? IDC_HAND : IDC_ARROW));
            return 0;
        }

        case WM_MOUSELEAVE:
            self->tracking_mouse_ = false;
            if (self->hovered_btn_idx_ >= 0 || self->pressed_btn_idx_ >= 0) {
                self->hovered_btn_idx_ = -1;
                self->pressed_btn_idx_ = -1;
                InvalidateRect(hwnd, nullptr, FALSE);
            }
            return 0;

        case WM_LBUTTONDOWN: {
            POINT pt{static_cast<short>(LOWORD(lp)), static_cast<short>(HIWORD(lp))};
            bool hit_btn = false;
            for (int i = 0; i < static_cast<int>(self->panel_buttons_.size()); ++i) {
                if (self->panel_buttons_[i].enabled && PtInRect(&self->panel_buttons_[i].rc, pt)) {
                    self->pressed_btn_idx_ = i;
                    SetCapture(hwnd);
                    InvalidateRect(hwnd, nullptr, FALSE);
                    hit_btn = true;
                    break;
                }
            }
            if (!hit_btn) self->close_dropdown();
            return 0;
        }

        case WM_LBUTTONUP: {
            if (self->pressed_btn_idx_ >= 0) {
                int idx = self->pressed_btn_idx_;
                self->pressed_btn_idx_ = -1;
                ReleaseCapture();
                POINT pt{static_cast<short>(LOWORD(lp)), static_cast<short>(HIWORD(lp))};
                InvalidateRect(hwnd, nullptr, FALSE);
                if (idx < static_cast<int>(self->panel_buttons_.size())) {
                    auto btn = self->panel_buttons_[idx];
                    if (btn.enabled && PtInRect(&btn.rc, pt)) {
                        self->handle_panel_action(btn.id, btn.param);
                    }
                }
                return 0;
            }
            return 0;
        }

        case WM_KEYDOWN:
            if (wp == VK_ESCAPE) {
                if (self->dropdown_hwnd_) self->close_dropdown();
                else self->hide_panel();
                return 0;
            }
            break;

        case WM_ACTIVATE: {
            if (LOWORD(wp) == WA_INACTIVE && IsWindowVisible(hwnd)) {
                if (self->suppress_auto_dismiss_) return 0;
                if (GetTickCount64() - self->panel_open_tick_ < 550) return 0;
                POINT cpt{};
                GetCursorPos(&cpt);
                RECT prc{};
                GetWindowRect(hwnd, &prc);
                if (PtInRect(&prc, cpt)) return 0;
                if (self->dropdown_hwnd_ && IsWindowVisible(self->dropdown_hwnd_)) {
                    RECT drc{};
                    GetWindowRect(self->dropdown_hwnd_, &drc);
                    if (PtInRect(&drc, cpt)) return 0;
                }
                for (const auto* p : self->ext_popups_) {
                    if (p && p->hwnd && IsWindowVisible(p->hwnd)) {
                        RECT poprc{};
                        GetWindowRect(p->hwnd, &poprc);
                        if (PtInRect(&poprc, cpt)) return 0;
                    }
                }
                HWND target = reinterpret_cast<HWND>(lp);
                if (target && self->is_our_child_window(target)) return 0;
                HWND fg = GetForegroundWindow();
                if (fg && self->is_our_child_window(fg)) return 0;
                self->hide_panel();
            }
            return 0;
        }

        case WM_PAINT: {
            PAINTSTRUCT ps{};
            HDC hdc = BeginPaint(hwnd, &ps);
            RECT rc{};
            GetClientRect(hwnd, &rc);
            self->paint_panel(hdc, rc.right - rc.left, rc.bottom - rc.top);
            EndPaint(hwnd, &ps);
            return 0;
        }

        case WM_CLOSE:
            if (self->running_.load()) {
                self->hide_panel();
                return 0;
            }
            KillTimer(hwnd, TIMER_ZORDER_GUARD);
            DestroyWindow(hwnd);
            return 0;
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}

LRESULT CALLBACK YtmEngine::dropdown_wnd_proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    YtmEngine* self = reinterpret_cast<YtmEngine*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    if (msg == WM_NCCREATE) {
        auto* cs = reinterpret_cast<CREATESTRUCTW*>(lp);
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(cs->lpCreateParams));
        return DefWindowProcW(hwnd, msg, wp, lp);
    }
    if (!self) return DefWindowProcW(hwnd, msg, wp, lp);

    switch (msg) {
        case WM_ERASEBKGND: return 1;
        case WM_PAINT: {
            PAINTSTRUCT ps{};
            HDC hdc = BeginPaint(hwnd, &ps);
            RECT rc{};
            GetClientRect(hwnd, &rc);
            self->paint_dropdown(hdc, rc.right - rc.left, rc.bottom - rc.top);
            EndPaint(hwnd, &ps);
            return 0;
        }
        case WM_MOUSEMOVE: {
            if (!self->dropdown_tracking_) {
                TRACKMOUSEEVENT tme{sizeof(tme), TME_LEAVE, hwnd, 0};
                TrackMouseEvent(&tme);
                self->dropdown_tracking_ = true;
            }
            int y = static_cast<short>(HIWORD(lp));
            int idx = (y >= 6) ? ((y - 6) / 34) : -1;
            if (idx < 0 || idx >= static_cast<int>(self->dropdown_items_.size())) idx = -1;
            if (idx != self->dropdown_hover_) {
                self->dropdown_hover_ = idx;
                InvalidateRect(hwnd, nullptr, FALSE);
            }
            return 0;
        }
        case WM_MOUSELEAVE:
            self->dropdown_tracking_ = false;
            if (self->dropdown_hover_ != -1) {
                self->dropdown_hover_ = -1;
                InvalidateRect(hwnd, nullptr, FALSE);
            }
            return 0;
        case WM_LBUTTONUP: {
            int y = static_cast<short>(HIWORD(lp));
            int idx = (y >= 6) ? ((y - 6) / 34) : -1;
            if (idx >= 0 && idx < static_cast<int>(self->dropdown_items_.size())) {
                self->on_dropdown_select(idx);
            } else {
                self->close_dropdown();
            }
            return 0;
        }
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}

LRESULT CALLBACK YtmEngine::popup_wnd_proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    YtmEngine* self = reinterpret_cast<YtmEngine*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    if (msg == WM_NCCREATE) {
        auto* cs = reinterpret_cast<CREATESTRUCTW*>(lp);
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(cs->lpCreateParams));
        return DefWindowProcW(hwnd, msg, wp, lp);
    }
    auto* pop = reinterpret_cast<ExtPopup*>(GetPropW(hwnd, L"YtmExtPopupPtr"));
    switch (msg) {
        case WM_SIZE:
            if (pop && pop->controller) {
                RECT rc{};
                GetClientRect(hwnd, &rc);
                pop->controller->put_Bounds(rc);
            }
            return 0;
        case WM_GETMINMAXINFO: {
            auto* mmi = reinterpret_cast<MINMAXINFO*>(lp);
            mmi->ptMinTrackSize.x = 340;
            mmi->ptMinTrackSize.y = 360;
            return 0;
        }
        case WM_CLOSE:
            if (self && pop) {
                self->ext_popups_.erase(std::remove(self->ext_popups_.begin(), self->ext_popups_.end(), pop),
                                        self->ext_popups_.end());
                if (pop->controller) { pop->controller->Close(); pop->controller->Release(); }
                if (pop->webview) pop->webview->Release();
                RemovePropW(hwnd, L"YtmExtPopupPtr");
                delete pop;
                if (self->panel_hwnd_ && IsWindowVisible(self->panel_hwnd_)) {
                    SetForegroundWindow(self->panel_hwnd_);
                }
            }
            DestroyWindow(hwnd);
            return 0;
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}

LRESULT CALLBACK YtmEngine::add_pl_wnd_proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    YtmEngine* self = reinterpret_cast<YtmEngine*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    if (msg == WM_NCCREATE) {
        auto* cs = reinterpret_cast<CREATESTRUCTW*>(lp);
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(cs->lpCreateParams));
        return DefWindowProcW(hwnd, msg, wp, lp);
    }
    if (!self) return DefWindowProcW(hwnd, msg, wp, lp);

    switch (msg) {
        case WM_CTLCOLORSTATIC: {
            HDC hdc = reinterpret_cast<HDC>(wp);
            HWND ctrl = reinterpret_cast<HWND>(lp);
            SetTextColor(hdc, GetDlgCtrlID(ctrl) == ID_PL_STATIC_ERR ? RGB(245, 95, 102) : RGB(225, 228, 240));
            SetBkColor(hdc, RGB(22, 24, 34));
            return reinterpret_cast<LRESULT>(self->brush_card_);
        }
        case WM_COMMAND: {
            int id = LOWORD(wp);
            if (id == ID_PL_BTN_CANCEL || id == IDCANCEL) {
                DestroyWindow(hwnd);
                self->add_pl_hwnd_ = nullptr;
                return 0;
            }
            if (id == ID_PL_BTN_OK || id == IDOK) {
                std::string url = get_window_text_utf8(GetDlgItem(hwnd, ID_PL_EDIT_URL));
                std::string title = get_window_text_utf8(GetDlgItem(hwnd, ID_PL_EDIT_TITLE));
                PlaylistItem added;
                std::string err;
                if (!self->settings_.add_custom_playlist(url, title, added, err)) {
                    std::wstring werr = utf8_to_wide(err);
                    SetWindowTextW(GetDlgItem(hwnd, ID_PL_STATIC_ERR), werr.c_str());
                    return 0;
                }
                DestroyWindow(hwnd);
                self->add_pl_hwnd_ = nullptr;
                self->notify_ui();
                self->open_playlist(added.url, false);
                return 0;
            }
            break;
        }
        case WM_CLOSE:
            DestroyWindow(hwnd);
            self->add_pl_hwnd_ = nullptr;
            return 0;
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}

LRESULT CALLBACK YtmEngine::add_track_wnd_proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    YtmEngine* self = reinterpret_cast<YtmEngine*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    if (msg == WM_NCCREATE) {
        auto* cs = reinterpret_cast<CREATESTRUCTW*>(lp);
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(cs->lpCreateParams));
        return DefWindowProcW(hwnd, msg, wp, lp);
    }
    if (!self) return DefWindowProcW(hwnd, msg, wp, lp);

    switch (msg) {
        case WM_CTLCOLORSTATIC: {
            HDC hdc = reinterpret_cast<HDC>(wp);
            HWND ctrl = reinterpret_cast<HWND>(lp);
            bool is_err = (GetDlgCtrlID(ctrl) == ID_TRK_STATIC_ERR);
            std::string cur_txt = is_err ? get_window_text_utf8(ctrl) : "";
            bool has_err_msg = is_err && (cur_txt.rfind("Некоррект", 0) == 0 || cur_txt.rfind("Введите", 0) == 0);
            SetTextColor(hdc, has_err_msg ? RGB(245, 95, 102) : (is_err ? RGB(145, 152, 175) : RGB(225, 228, 240)));
            SetBkColor(hdc, RGB(22, 24, 34));
            return reinterpret_cast<LRESULT>(self->brush_card_);
        }
        case WM_COMMAND: {
            int id = LOWORD(wp);
            if (id == ID_TRK_BTN_CANCEL || id == IDCANCEL) {
                DestroyWindow(hwnd);
                self->add_track_hwnd_ = nullptr;
                return 0;
            }
            if (id == ID_TRK_BTN_QUEUE || id == ID_TRK_BTN_PLAY || id == IDOK) {
                std::string url = get_window_text_utf8(GetDlgItem(hwnd, ID_TRK_EDIT_URL));
                auto parsed = parse_youtube_media_input(url);
                if (!parsed.ok) {
                    std::wstring werr = utf8_to_wide(parsed.error);
                    SetWindowTextW(GetDlgItem(hwnd, ID_TRK_STATIC_ERR), werr.c_str());
                    InvalidateRect(GetDlgItem(hwnd, ID_TRK_STATIC_ERR), nullptr, TRUE);
                    return 0;
                }
                DestroyWindow(hwnd);
                self->add_track_hwnd_ = nullptr;
                if (id == ID_TRK_BTN_PLAY) {
                    self->play_track_by_url(url);
                } else {
                    self->add_track_to_queue_by_url(url, false);
                }
                return 0;
            }
            break;
        }
        case WM_CLOSE:
            DestroyWindow(hwnd);
            self->add_track_hwnd_ = nullptr;
            return 0;
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}

LRESULT CALLBACK YtmEngine::search_wnd_proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    YtmEngine* self = reinterpret_cast<YtmEngine*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    if (msg == WM_NCCREATE) {
        auto* cs = reinterpret_cast<CREATESTRUCTW*>(lp);
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(cs->lpCreateParams));
        return DefWindowProcW(hwnd, msg, wp, lp);
    }
    if (!self) return DefWindowProcW(hwnd, msg, wp, lp);

    switch (msg) {
        case WM_CTLCOLORSTATIC: {
            HDC hdc = reinterpret_cast<HDC>(wp);
            SetTextColor(hdc, RGB(225, 228, 240));
            SetBkColor(hdc, RGB(22, 24, 34));
            return reinterpret_cast<LRESULT>(self->brush_card_);
        }
        case WM_COMMAND: {
            int id = LOWORD(wp);
            if (id == ID_SRCH_BTN_CANCEL || id == IDCANCEL) {
                DestroyWindow(hwnd);
                self->search_hwnd_ = nullptr;
                return 0;
            }
            if (id == ID_SRCH_BTN_CLEAR) {
                SetWindowTextW(GetDlgItem(hwnd, ID_SRCH_EDIT), L"");
                SetFocus(GetDlgItem(hwnd, ID_SRCH_EDIT));
                return 0;
            }
            if (id == ID_SRCH_BTN_GO || id == IDOK) {
                std::string q = get_window_text_utf8(GetDlgItem(hwnd, ID_SRCH_EDIT));
                if (!trim_copy(q).empty()) {
                    self->search_query(q);
                }
                DestroyWindow(hwnd);
                self->search_hwnd_ = nullptr;
                return 0;
            }
            break;
        }
        case WM_CLOSE:
            DestroyWindow(hwnd);
            self->search_hwnd_ = nullptr;
            return 0;
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}

void YtmEngine::create_dock_pill_window() {
    HINSTANCE hinst = dll_hinstance();
    UnregisterClassW(kClsDockPill, hinst);
    WNDCLASSEXW wc{};
    wc.cbSize = sizeof(wc);
    wc.lpfnWndProc = dock_pill_wnd_proc;
    wc.hInstance = hinst;
    wc.hCursor = LoadCursorW(nullptr, IDC_HAND);
    wc.hbrBackground = brush_bg_;
    wc.lpszClassName = kClsDockPill;
    RegisterClassExW(&wc);

    dock_pill_hwnd_ = CreateWindowExW(
        WS_EX_TOOLWINDOW | WS_EX_TOPMOST | WS_EX_NOACTIVATE,
        kClsDockPill, L"",
        WS_POPUP,
        -1000, -1000, 316, 38,
        nullptr, nullptr, hinst, this);

    if (dock_pill_hwnd_) {
        apply_dark_window_style(dock_pill_hwnd_, true);
    }
}

void YtmEngine::update_dock_pill_layout_and_visibility() {
    if (!dock_pill_hwnd_) return;

    HWND dock_hwnd = find_host_window_by_class(L"OvergridNativeDockBar");
    bool host_dock_visible = (dock_hwnd && IsWindowVisible(dock_hwnd));
    bool should_show = overlay_open_ || dock_visible_ || host_dock_visible;
    if (!should_show) {
        KillTimer(dock_pill_hwnd_, TIMER_DOCK_SYNC);
        SetWindowLongPtrW(dock_pill_hwnd_, GWLP_HWNDPARENT, 0);
        if (IsWindowVisible(dock_pill_hwnd_)) ShowWindow(dock_pill_hwnd_, SW_HIDE);
        return;
    }

    RECT wa{};
    SystemParametersInfoW(SPI_GETWORKAREA, 0, &wa, 0);
    int sw = wa.right - wa.left;
    int sh = wa.bottom - wa.top;

    RECT drc{};
    bool have_dock_rc = (dock_hwnd && GetWindowRect(dock_hwnd, &drc) &&
                         (drc.right > drc.left) && (drc.bottom > drc.top));
    if (have_dock_rc) {
        int dw = drc.right - drc.left;
        int dh = drc.bottom - drc.top;
        if (dh > dw * 2) {
            dock_edge_ = (drc.left < wa.left + sw / 2) ? 2 : 3;
        } else {
            dock_edge_ = (drc.top < wa.top + sh / 2) ? 0 : 1;
        }
    }

    bool horiz = (dock_edge_ == 0 || dock_edge_ == 1);
    int w = horiz ? 316 : 38;
    int h = 38;
    int x = wa.left + (sw - w) / 2;
    int y = wa.top + 6;

    if (horiz) {
        if (have_dock_rc) {
            int dw = drc.right - drc.left;
            int dh = drc.bottom - drc.top;
            if (dw < static_cast<int>(sw * 0.82)) {
                x = drc.right + 6;
                if (x + w > wa.right - 8) x = drc.left - w - 6;
            } else {
                x = wa.left + (sw / 2) + 215;
                if (x + w > wa.right - 12) x = wa.right - w - 12;
            }
            if (dock_edge_ == 0) {
                y = drc.top + std::clamp((std::min(dh, 52) - h) / 2, 4, 10);
            } else {
                y = drc.bottom - h - std::clamp((std::min(dh, 52) - h) / 2, 4, 10);
            }
        } else {
            x = wa.left + (sw / 2) + 215;
            if (x + w > wa.right - 12) x = wa.right - w - 12;
            y = (dock_edge_ == 0) ? (wa.top + 6) : (wa.bottom - h - 6);
        }
    } else {
        if (have_dock_rc) {
            int dw = drc.right - drc.left;
            int dh = drc.bottom - drc.top;
            x = (dock_edge_ == 2)
                ? (drc.left + std::clamp((std::min(dw, 52) - w) / 2, 4, 10))
                : (drc.right - w - std::clamp((std::min(dw, 52) - w) / 2, 4, 10));
            if (dh < static_cast<int>(sh * 0.82)) {
                y = drc.bottom + 6;
                if (y + h > wa.bottom - 8) y = drc.top - h - 6;
            } else {
                y = wa.top + (sh / 2) + 180;
            }
        } else {
            x = (dock_edge_ == 2) ? (wa.left + 6) : (wa.right - w - 6);
            y = wa.top + (sh / 2) + 180;
        }
    }

    if (dock_hwnd) {
        SetWindowLongPtrW(dock_pill_hwnd_, GWLP_HWNDPARENT, reinterpret_cast<LONG_PTR>(dock_hwnd));
    }

    SetWindowPos(dock_pill_hwnd_, HWND_TOPMOST, x, y, w, h, SWP_NOACTIVATE | SWP_SHOWWINDOW);
    ShowWindow(dock_pill_hwnd_, SW_SHOWNOACTIVATE);
    SetTimer(dock_pill_hwnd_, TIMER_DOCK_SYNC, 400, nullptr);
    InvalidateRect(dock_pill_hwnd_, nullptr, FALSE);
}

void YtmEngine::paint_dock_pill(HDC hdc, int w, int h) {
    HDC memdc = CreateCompatibleDC(hdc);
    HBITMAP bmp = CreateCompatibleBitmap(hdc, w, h);
    HGDIOBJ oldbmp = SelectObject(memdc, bmp);

    {
        Gdiplus::Graphics g(memdc);
        g.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);
        g.SetTextRenderingHint(Gdiplus::TextRenderingHintClearTypeGridFit);

        PlayerState st = state_snapshot();
        ArtworkEntry art = artwork_.get_or_fetch(st.artwork_url);

        Gdiplus::SolidBrush br_bg(Gdiplus::Color(255, 18, 20, 30));
        g.FillRectangle(&br_bg, 0, 0, w, h);

        Gdiplus::FontFamily fam(L"Segoe UI");
        Gdiplus::Font f_bold(&fam, 11.5f, Gdiplus::FontStyleBold, Gdiplus::UnitPixel);
        Gdiplus::Font f_sub(&fam, 9.5f, Gdiplus::FontStyleRegular, Gdiplus::UnitPixel);
        Gdiplus::Font f_ic(&fam, 12.0f, Gdiplus::FontStyleBold, Gdiplus::UnitPixel);

        Gdiplus::StringFormat sf_center;
        sf_center.SetAlignment(Gdiplus::StringAlignmentCenter);
        sf_center.SetLineAlignment(Gdiplus::StringAlignmentCenter);
        sf_center.SetFormatFlags(Gdiplus::StringFormatFlagsNoWrap);

        Gdiplus::StringFormat sf_left;
        sf_left.SetAlignment(Gdiplus::StringAlignmentNear);
        sf_left.SetLineAlignment(Gdiplus::StringAlignmentCenter);
        sf_left.SetTrimming(Gdiplus::StringTrimmingEllipsisCharacter);
        sf_left.SetFormatFlags(Gdiplus::StringFormatFlagsNoWrap);

        Gdiplus::Color art_col = art.loaded
            ? Gdiplus::Color(255, (art.accent_argb >> 16) & 0xFF, (art.accent_argb >> 8) & 0xFF, art.accent_argb & 0xFF)
            : Gdiplus::Color(255, 235, 44, 80);

        if (w <= 48) {
            Gdiplus::RectF ar(3.0f, 3.0f, static_cast<float>(w - 6), static_cast<float>(h - 6));
            Gdiplus::SolidBrush br_a(art_col);
            fill_round_rect(g, ar, 9.0f, br_a);
            Gdiplus::SolidBrush br_w(Gdiplus::Color(255, 255, 255, 255));
            if (dock_hover_zone_ != 0) {
                Gdiplus::SolidBrush br_scrim(Gdiplus::Color(150, 10, 12, 18));
                fill_round_rect(g, ar, 9.0f, br_scrim);
                g.DrawString(st.is_playing ? L"⏸" : L"▶", -1, &f_ic, ar, &sf_center, &br_w);
            } else {
                g.DrawString(L"♪", -1, &f_ic, ar, &sf_center, &br_w);
            }
            if (st.is_playing) {
                Gdiplus::SolidBrush br_g(Gdiplus::Color(255, 58, 210, 120));
                g.FillEllipse(&br_g, static_cast<float>(w - 11), static_cast<float>(h - 11), 7.0f, 7.0f);
            }
        } else {
            if (dock_hover_zone_ == 1) {
                Gdiplus::SolidBrush br_h(Gdiplus::Color(255, 28, 32, 46));
                fill_round_rect(g, Gdiplus::RectF(3.0f, 3.0f, 206.0f, static_cast<float>(h - 6)), 8.0f, br_h);
            }

            Gdiplus::RectF ar(7.0f, 6.0f, 26.0f, 26.0f);
            Gdiplus::SolidBrush br_a(art_col);
            fill_round_rect(g, ar, 7.0f, br_a);
            Gdiplus::SolidBrush br_w(Gdiplus::Color(255, 255, 255, 255));
            g.DrawString(L"♪", -1, &f_bold, ar, &sf_center, &br_w);
            if (st.is_playing) {
                Gdiplus::SolidBrush br_g(Gdiplus::Color(255, 58, 210, 120));
                g.FillEllipse(&br_g, 26.0f, 25.0f, 7.0f, 7.0f);
            }

            Gdiplus::SolidBrush br_txt(Gdiplus::Color(255, 240, 242, 248));
            Gdiplus::SolidBrush br_sub(Gdiplus::Color(255, 152, 160, 184));
            if (st.has_active_track()) {
                Gdiplus::RectF tr(39.0f, 4.0f, 166.0f, 16.0f);
                g.DrawString(utf8_to_wide(st.title).c_str(), -1, &f_bold, tr, &sf_left, &br_txt);
                Gdiplus::RectF sr(39.0f, 19.0f, 166.0f, 14.0f);
                g.DrawString(utf8_to_wide(st.artist).c_str(), -1, &f_sub, sr, &sf_left, &br_sub);
            } else {
                Gdiplus::RectF tr(39.0f, 4.0f, 166.0f, 30.0f);
                g.DrawString(L"YouTube Music", -1, &f_bold, tr, &sf_left, &br_txt);
            }

            Gdiplus::Pen pen_div(Gdiplus::Color(35, 255, 255, 255), 1.0f);
            g.DrawLine(&pen_div, 212, 10, 212, h - 10);

            struct Btn { int zone; float x; const wchar_t* lbl; bool acc; };
            Btn btns[3] = {
                {2, 218.0f, L"⏮", false},
                {3, 250.0f, st.is_playing ? L"⏸" : L"▶", true},
                {4, 282.0f, L"⏭", false}
            };
            for (const auto& b : btns) {
                Gdiplus::RectF br(b.x, 6.0f, 26.0f, 26.0f);
                bool hov = (dock_hover_zone_ == b.zone);
                if (b.acc) {
                    Gdiplus::SolidBrush bb(hov ? Gdiplus::Color(255, 255, 68, 102) : Gdiplus::Color(255, 235, 44, 80));
                    fill_round_rect(g, br, 13.0f, bb);
                } else if (hov) {
                    Gdiplus::SolidBrush bb(Gdiplus::Color(255, 46, 52, 74));
                    fill_round_rect(g, br, 8.0f, bb);
                }
                g.DrawString(b.lbl, -1, &f_ic, br, &sf_center, &br_w);
            }
        }

        Gdiplus::Pen pen_o(Gdiplus::Color(48, 255, 255, 255), 1.0f);
        g.DrawRectangle(&pen_o, 0, 0, w - 1, h - 1);
    }

    BitBlt(hdc, 0, 0, w, h, memdc, 0, 0, SRCCOPY);
    SelectObject(memdc, oldbmp);
    DeleteObject(bmp);
    DeleteDC(memdc);
}

LRESULT CALLBACK YtmEngine::dock_pill_wnd_proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    YtmEngine* self = reinterpret_cast<YtmEngine*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    if (msg == WM_NCCREATE) {
        auto* cs = reinterpret_cast<CREATESTRUCTW*>(lp);
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(cs->lpCreateParams));
        return DefWindowProcW(hwnd, msg, wp, lp);
    }
    if (!self) return DefWindowProcW(hwnd, msg, wp, lp);

    auto zone_at = [&](int x, int w) -> int {
        if (w <= 48) return 3;
        if (x < 212) return 1;
        if (x < 248) return 2;
        if (x < 280) return 3;
        return 4;
    };

    switch (msg) {
        case WM_TIMER:
            if (wp == TIMER_DOCK_SYNC) self->update_dock_pill_layout_and_visibility();
            return 0;
        case WM_ERASEBKGND: return 1;
        case WM_PAINT: {
            PAINTSTRUCT ps{};
            HDC hdc = BeginPaint(hwnd, &ps);
            RECT rc{}; GetClientRect(hwnd, &rc);
            self->paint_dock_pill(hdc, rc.right - rc.left, rc.bottom - rc.top);
            EndPaint(hwnd, &ps);
            return 0;
        }
        case WM_MOUSEMOVE: {
            if (!self->dock_tracking_) {
                TRACKMOUSEEVENT tme{sizeof(tme), TME_LEAVE, hwnd, 0};
                TrackMouseEvent(&tme);
                self->dock_tracking_ = true;
            }
            RECT rc{}; GetClientRect(hwnd, &rc);
            int z = zone_at(static_cast<short>(LOWORD(lp)), rc.right - rc.left);
            if (z != self->dock_hover_zone_) {
                self->dock_hover_zone_ = z;
                InvalidateRect(hwnd, nullptr, FALSE);
            }
            return 0;
        }
        case WM_MOUSELEAVE:
            self->dock_tracking_ = false;
            if (self->dock_hover_zone_ != 0) {
                self->dock_hover_zone_ = 0;
                InvalidateRect(hwnd, nullptr, FALSE);
            }
            return 0;
        case WM_LBUTTONUP: {
            RECT rc{}; GetClientRect(hwnd, &rc);
            int w = rc.right - rc.left;
            int z = zone_at(static_cast<short>(LOWORD(lp)), w);
            if (w <= 48) {
                if (self->state_snapshot().has_active_track()) self->toggle_play_pause();
                else self->show_panel(false);
            } else {
                if (z == 1) self->show_panel(false);
                else if (z == 2) self->prev_track();
                else if (z == 3) self->toggle_play_pause();
                else if (z == 4) self->next_track();
            }
            return 0;
        }
        case WM_RBUTTONUP:
            self->show_panel(false);
            return 0;
        case WM_MOUSEWHEEL: {
            short delta = GET_WHEEL_DELTA_WPARAM(wp);
            if (delta > 0) self->prev_track();
            else if (delta < 0) self->next_track();
            return 0;
        }
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}

void YtmEngine::destroy_inline_input_box() {
    if (inline_search_edit_) {
        RevokeDragDrop(inline_search_edit_);
        inline_search_edit_ = nullptr;
    }
    if (inline_search_hwnd_) {
        RevokeDragDrop(inline_search_hwnd_);
        DestroyWindow(inline_search_hwnd_);
        inline_search_hwnd_ = nullptr;
    }
    if (inline_drop_target_) {
        inline_drop_target_->Release();
        inline_drop_target_ = nullptr;
    }
}

void YtmEngine::create_inline_input_box(int mode, int sx, int sy, int w, int h) {
    destroy_inline_input_box();
    inline_input_mode_ = mode;

    HINSTANCE hinst = dll_hinstance();
    WNDCLASSEXW wc{};
    wc.cbSize = sizeof(wc);
    wc.lpfnWndProc = inline_search_wnd_proc;
    wc.hInstance = hinst;
    wc.hCursor = LoadCursorW(nullptr, IDC_IBEAM);
    wc.hbrBackground = brush_card_;
    wc.lpszClassName = kClsInlineSearch;
    RegisterClassExW(&wc);

    inline_search_hwnd_ = CreateWindowExW(
        WS_EX_TOOLWINDOW | WS_EX_TOPMOST,
        kClsInlineSearch, L"",
        WS_POPUP | WS_BORDER,
        sx, sy, std::max(120, w), std::max(26, h),
        nullptr, nullptr, hinst, this);
    if (!inline_search_hwnd_) return;

    apply_dark_window_style(inline_search_hwnd_, true);
    COLORREF border = (mode == 1) ? RGB(52, 211, 153) : RGB(235, 44, 80);
    DwmSetWindowAttribute(inline_search_hwnd_, DWMWA_BORDER_COLOR, &border, sizeof(border));

    std::wstring init_text = (mode == 0) ? utf8_to_wide(state_snapshot().last_search_query) : L"";
    inline_search_edit_ = CreateWindowExW(
        0, L"EDIT", init_text.c_str(),
        WS_CHILD | WS_VISIBLE | ES_AUTOHSCROLL,
        8, 5, std::max(80, w - 16), std::max(18, h - 10),
        inline_search_hwnd_, reinterpret_cast<HMENU>(ID_SRCH_EDIT),
        hinst, nullptr);
    SendMessageW(inline_search_edit_, WM_SETFONT, reinterpret_cast<WPARAM>(font_ui_), TRUE);
    set_ctrl_dark(inline_search_edit_);

    if (mode == 1) {
        SendMessageW(inline_search_edit_, EM_SETCUEBANNER, TRUE,
                     reinterpret_cast<LPARAM>(L"Ссылка YouTube / название трека (Enter — в очередь)"));
    }

    // Register OLE Drag & Drop directly on the inline box so dragging a browser video onto it works too!
    auto alive = alive_token_;
    inline_drop_target_ = new YtmDropTarget(
        [this, alive](bool hov) {
            if (alive && alive->load()) set_drop_hovered(hov);
        },
        [this, alive](const std::string& dropped) {
            if (!alive || !alive->load()) return;
            if (inline_input_mode_ == 1) {
                add_input_to_queue(dropped, false);
            } else {
                search_query(dropped);
            }
            close_inline_search();
        });
    RegisterDragDrop(inline_search_hwnd_, inline_drop_target_);
    RegisterDragDrop(inline_search_edit_, inline_drop_target_);

    SetPropW(inline_search_edit_, L"YtmEnginePtr", this);
    static WNDPROC orig_edit_proc = nullptr;
    WNDPROC prev_proc = reinterpret_cast<WNDPROC>(SetWindowLongPtrW(
        inline_search_edit_, GWLP_WNDPROC,
        reinterpret_cast<LONG_PTR>(+[](HWND h, UINT m, WPARAM wparam, LPARAM lparam) -> LRESULT {
            auto* eng = reinterpret_cast<YtmEngine*>(GetPropW(h, L"YtmEnginePtr"));
            if (m == WM_KEYDOWN) {
                if (wparam == VK_RETURN && eng) {
                    std::string q = get_window_text_utf8(h);
                    if (!trim_copy(q).empty()) {
                        if (eng->inline_input_mode_ == 1) {
                            bool play_now = (GetKeyState(VK_SHIFT) & 0x8000) != 0;
                            eng->add_input_to_queue(q, play_now);
                        } else {
                            eng->search_query(q);
                        }
                    }
                    eng->close_inline_search();
                    return 0;
                }
                if (wparam == VK_ESCAPE && eng) {
                    eng->close_inline_search();
                    return 0;
                }
            }
            return CallWindowProcW(orig_edit_proc, h, m, wparam, lparam);
        })));
    if (!orig_edit_proc) orig_edit_proc = prev_proc;

    SetWindowPos(inline_search_hwnd_, HWND_TOPMOST, sx, sy, std::max(120, w), std::max(26, h), SWP_SHOWWINDOW);
    ShowWindow(inline_search_hwnd_, SW_SHOW);
    SetForegroundWindow(inline_search_hwnd_);
    SetFocus(inline_search_edit_);
    SendMessageW(inline_search_edit_, EM_SETSEL, 0, -1);
}

void YtmEngine::create_drop_target_window() {
    if (drop_target_hwnd_) return;
    HINSTANCE hinst = dll_hinstance();
    WNDCLASSEXW wc{};
    wc.cbSize = sizeof(wc);
    wc.lpfnWndProc = drop_target_wnd_proc;
    wc.hInstance = hinst;
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wc.hbrBackground = brush_card_;
    wc.lpszClassName = kClsDropTarget;
    RegisterClassExW(&wc);

    // Nearly invisible (alpha=1) layered topmost catcher shown ONLY while an external drag
    // approaches the Queue input field on the widget. Never steals focus (WS_EX_NOACTIVATE).
    drop_target_hwnd_ = CreateWindowExW(
        WS_EX_LAYERED | WS_EX_TOPMOST | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE,
        kClsDropTarget, L"",
        WS_POPUP,
        -32000, -32000, 100, 32,
        nullptr, nullptr, hinst, this);
    if (!drop_target_hwnd_) return;

    SetLayeredWindowAttributes(drop_target_hwnd_, 0, 1, LWA_ALPHA);

    auto alive = alive_token_;
    zone_drop_target_ = new YtmDropTarget(
        [this, alive](bool hov) {
            if (alive && alive->load()) set_drop_hovered(hov);
        },
        [this, alive](const std::string& dropped) {
            if (!alive || !alive->load()) return;
            if (drop_target_hwnd_ && IsWindowVisible(drop_target_hwnd_)) {
                ShowWindow(drop_target_hwnd_, SW_HIDE);
            }
            drop_target_visible_.store(false);
            external_drag_active_.store(false);
            set_drop_hovered(false);
            add_input_to_queue(dropped, false);
        });
    RegisterDragDrop(drop_target_hwnd_, zone_drop_target_);
}

bool YtmEngine::compute_queue_drop_screen_rect(RECT& out_rc) const {
    QueueDropZone z;
    {
        std::lock_guard<std::mutex> lk(drop_zone_mtx_);
        z = drop_zone_;
    }
    if (z.last_seen_tick == 0 || z.fw <= 10.0f || z.fh <= 10.0f) return false;
    if ((GetTickCount64() - z.last_seen_tick) > 3500) return false;

    DWORD my_pid = GetCurrentProcessId();
    HWND best = nullptr;
    double best_err = 1e9;
    float best_scale = 1.0f;
    RECT best_wr{};

    HWND cur = nullptr;
    while ((cur = FindWindowExW(nullptr, cur, L"OvergridNativeWidgetTile", nullptr)) != nullptr) {
        if (!IsWindowVisible(cur)) continue;
        DWORD pid = 0;
        GetWindowThreadProcessId(cur, &pid);
        if (pid != my_pid) continue;
        RECT wr{};
        if (!GetWindowRect(cur, &wr)) continue;
        UINT dpi = GetDpiForWindow(cur);
        float scale = dpi > 0 ? (static_cast<float>(dpi) / 96.0f) : 1.0f;
        double ew = std::abs((wr.right - wr.left) - z.tile_w * scale);
        double eh = std::abs((wr.bottom - wr.top) - z.tile_h * scale);
        double err = ew + eh;
        if (err < best_err && err < 24.0) {
            best_err = err;
            best = cur;
            best_scale = scale;
            best_wr = wr;
        }
    }
    if (!best) return false;

    out_rc.left   = best_wr.left + static_cast<LONG>(std::lround(z.fx * best_scale));
    out_rc.top    = best_wr.top  + static_cast<LONG>(std::lround(z.fy * best_scale));
    out_rc.right  = best_wr.left + static_cast<LONG>(std::lround((z.fx + z.fw) * best_scale));
    out_rc.bottom = best_wr.top  + static_cast<LONG>(std::lround((z.fy + z.fh) * best_scale));
    return (out_rc.right > out_rc.left) && (out_rc.bottom > out_rc.top);
}

void YtmEngine::sync_drop_target_window(bool dragging, int mx, int my) {
    if (!drop_target_hwnd_ || !panel_hwnd_) return;
    if (!dragging) {
        SetTimer(panel_hwnd_, TIMER_DROP_HIDE, 90, nullptr);
        return;
    }
    KillTimer(panel_hwnd_, TIMER_DROP_HIDE);

    RECT rc{};
    if (!compute_queue_drop_screen_rect(rc)) {
        if (IsWindowVisible(drop_target_hwnd_)) ShowWindow(drop_target_hwnd_, SW_HIDE);
        drop_target_visible_.store(false);
        return;
    }

    RECT near_rc = rc;
    InflateRect(&near_rc, 52, 52);
    POINT pt{mx, my};
    if (PtInRect(&near_rc, pt) || drop_zone_hovered_.load()) {
        SetWindowPos(drop_target_hwnd_, HWND_TOPMOST,
                     rc.left, rc.top, rc.right - rc.left, rc.bottom - rc.top,
                     SWP_SHOWWINDOW | SWP_NOACTIVATE);
        drop_target_visible_.store(true);
    } else if (IsWindowVisible(drop_target_hwnd_)) {
        ShowWindow(drop_target_hwnd_, SW_HIDE);
        drop_target_visible_.store(false);
        set_drop_hovered(false);
    }
}

LRESULT CALLBACK YtmEngine::drop_target_wnd_proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    if (msg == WM_MOUSEACTIVATE) return MA_NOACTIVATE;
    return DefWindowProcW(hwnd, msg, wp, lp);
}

LRESULT CALLBACK YtmEngine::inline_search_wnd_proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    YtmEngine* self = reinterpret_cast<YtmEngine*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    if (msg == WM_NCCREATE) {
        auto* cs = reinterpret_cast<CREATESTRUCTW*>(lp);
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(cs->lpCreateParams));
        return DefWindowProcW(hwnd, msg, wp, lp);
    }
    if (!self) return DefWindowProcW(hwnd, msg, wp, lp);

    switch (msg) {
        case WM_CTLCOLOREDIT: {
            HDC hdc = reinterpret_cast<HDC>(wp);
            SetTextColor(hdc, RGB(242, 244, 250));
            SetBkColor(hdc, RGB(22, 24, 34));
            return reinterpret_cast<LRESULT>(self->brush_card_);
        }
        case WM_ACTIVATE:
            if (LOWORD(wp) == WA_INACTIVE) {
                self->destroy_inline_input_box();
                return 0;
            }
            break;
        case WM_CLOSE:
            self->destroy_inline_input_box();
            return 0;
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}

} // namespace ytm
