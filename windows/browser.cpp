// SPDX-License-Identifier: MIT
// Win32 browser. All volume I/O and export verification run on one worker.
// No service, shell extension, driver installation or automatic elevation.
#include "platform.hpp"
#include <windows.h>
#include <commctrl.h>
#include <shobjidl.h>

#include <algorithm>
#include <atomic>
#include <cstdio>
#include <thread>
#ifdef _MSC_VER
#pragma comment(linker,"/manifestdependency:\"type='win32' name='Microsoft.Windows.Common-Controls' version='6.0.0.0' processorArchitecture='*' publicKeyToken='6595b64144ccf1df' language='*'\"")
#endif

namespace diskbridge::app {
namespace {
enum Action { Image = 101, Usb, Choose, Up, List, Export, Cancel, CloseSource, Refresh };
enum class Job { open, scan, navigate, select, copy };

const wchar_t* tr(const wchar_t* en, const wchar_t* simplified, const wchar_t* traditional) {
    static const LANGID lang = GetUserDefaultUILanguage();
    if (PRIMARYLANGID(lang) != LANG_CHINESE) return en;
    return SUBLANGID(lang) == 2 || SUBLANGID(lang) == 4 ? simplified : traditional;
}

std::wstring wide(std::string_view s) {
    if (s.empty()) return {};
    if (!valid_utf8(s)) return L"Disk Bridge I/O error";
    return local_path(s).wstring();
}

std::wstring size_text(U64 size) {
    auto amount = static_cast<double>(size);
    unsigned i = 0;
    while (amount >= 1024 && i < 4) { amount /= 1024; ++i; }
    constexpr const wchar_t* units[] = {L"B", L"KiB", L"MiB", L"GiB", L"TiB"};
    wchar_t result[48]{};
    swprintf(result, std::size(result), i ? L"%.1f %ls" : L"%.0f %ls", amount, units[i]);
    return result;
}

template<class T> struct Com {
    T* object = nullptr;
    ~Com() { if (object) object->Release(); }
    T* operator->() const { return object; }
};

fs::path choose(HWND owner, bool folder) {
    Com<IFileOpenDialog> dlg;
    if (FAILED(CoCreateInstance(CLSID_FileOpenDialog, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&dlg.object))))
        throw Error("Cannot create the file picker");
    FILEOPENDIALOGOPTIONS options = FOS_FORCEFILESYSTEM | FOS_NOCHANGEDIR | FOS_PATHMUSTEXIST | FOS_DONTADDTORECENT;
    options |= folder ? FOS_PICKFOLDERS : FOS_FILEMUSTEXIST;
    if (FAILED(dlg->SetOptions(options))) throw Error("Cannot configure the file picker");
    COMDLG_FILTERSPEC extensions[] = {{L"APFS (*.img, *.raw, *.dmg)", L"*.img;*.raw;*.dmg"}, {L"*.*", L"*.*"}};
    if (!folder) dlg->SetFileTypes(2, extensions);
    dlg->SetTitle(folder ? tr(L"Choose a parent folder for a new copy", L"选择存放副本的位置，将自动新建文件夹", L"選擇副本位置，將自動新增資料夾")
                         : tr(L"Open a raw APFS or GPT image", L"打开原始 APFS 或 GPT 镜像", L"開啟原始 APFS 或 GPT 映像"));
    auto hr = dlg->Show(owner);
    if (hr == HRESULT_FROM_WIN32(ERROR_CANCELLED)) return {};
    Com<IShellItem> result;
    PWSTR name = nullptr;
    if (FAILED(hr) || FAILED(dlg->GetResult(&result.object)) || FAILED(result->GetDisplayName(SIGDN_FILESYSPATH, &name)))
        throw Error("Cannot read selected local path");
    fs::path path(name);
    CoTaskMemFree(name);
    return path;
}

std::wstring dated_folder() {
    SYSTEMTIME t{};
    GetLocalTime(&t);
    wchar_t label[80]{};
    swprintf(label, std::size(label), L"Disk Bridge %04d-%02d-%02d %02d-%02d-%02d",
        t.wYear, t.wMonth, t.wDay, t.wHour, t.wMinute, t.wSecond);
    return label;
}

struct Session {
    std::unique_ptr<Input> input;
    std::vector<Volume> volumes;
    std::unique_ptr<Reader> reader;
    std::size_t index = 0;
    std::string path = "/";
    std::vector<Entry> entries;
    std::wstring source;

    void navigate(std::string next) {
        reader->check();
        auto list = reader->children(reader->find(next).id);
        std::sort(list.begin(), list.end(), [](const Entry& a, const Entry& b) {
            if (a.kind != b.kind) return a.kind < b.kind;
            return a.name < b.name;
        });
        entries = std::move(list);
        path = std::move(next);
    }
};

struct Browser {
    HWND window{}, image{}, usb{}, choice{}, up{}, location{}, list{}, copy{}, cancel{}, close{}, refresh{}, status{}, hint{};
    HFONT font{};
    UINT dpi = 96;
    std::thread worker;
    std::atomic<bool> stopped{false}, finished{false};
    std::atomic<U64> written{0}, total{0}, checked{0};
    bool closing = false;
    Job job{};
    std::unique_ptr<Session> current;
    std::vector<unsigned> disks;
    std::wstring failure, outcome;
    // List view callbacks only use stable UI data, never the worker's Session.
    struct Row { std::wstring name, type, size; };
    std::vector<Row> rows;
    std::vector<std::wstring> labels;

    ~Browser() {
        stopped = true;
        if (worker.joinable()) worker.join();
        if (font) DeleteObject(font);
    }

    int px(int n) const { return MulDiv(n, static_cast<int>(dpi), 96); }
    bool busy() const { return worker.joinable(); }
    bool loaded() const { return !busy() && current && current->reader; }
    void check_stop() const { if (stopped) throw Error("Canceled"); }

    HWND control(const wchar_t* cls, const wchar_t* text, DWORD style, int id = 0) const {
        auto h = CreateWindowExW(0, cls, text, WS_CHILD | WS_VISIBLE | style, 0, 0, 1, 1, window,
                                 reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)), GetModuleHandleW(nullptr), nullptr);
        if (!h) throw Error("Could not create a Windows control");
        return h;
    }

    void set_font() {
        auto next = CreateFontW(-px(15), 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE, DEFAULT_CHARSET,
                   OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, DEFAULT_PITCH, L"Segoe UI");
        if (!next) return;
        for (auto h : {image, usb, choice, up, location, list, copy, cancel, close, refresh, status, hint})
            SendMessageW(h, WM_SETFONT, reinterpret_cast<WPARAM>(next), TRUE);
        if (font) DeleteObject(font);
        font = next;
    }

    void init() {
        dpi = GetDpiForWindow(window);
        auto button = [&](int id, const wchar_t* title) {
            return control(L"BUTTON", title, WS_TABSTOP | BS_PUSHBUTTON, id);
        };
        image = button(Image, tr(L"Open image…", L"打开镜像…", L"開啟映像…"));
        usb = button(Usb, tr(L"USB disks…", L"USB 硬盘…", L"USB 磁碟…"));
        choice = control(L"COMBOBOX", L"", WS_TABSTOP | CBS_DROPDOWNLIST | WS_VSCROLL, Choose);
        close = button(CloseSource, tr(L"Close source", L"关闭来源", L"關閉來源"));
        up = button(Up, tr(L"Up", L"上一级", L"上一層"));
        refresh = button(Refresh, tr(L"Reload", L"重读卷", L"重讀磁碟區"));
        location = control(L"STATIC", L"", SS_PATHELLIPSIS | SS_CENTERIMAGE | SS_NOPREFIX);
        list = control(WC_LISTVIEWW, L"", WS_TABSTOP | LVS_REPORT | LVS_SHOWSELALWAYS | LVS_OWNERDATA | LVS_SINGLESEL, List);
        ListView_SetExtendedListViewStyle(list, LVS_EX_FULLROWSELECT | LVS_EX_DOUBLEBUFFER | LVS_EX_LABELTIP);
        int i = 0;
        for (auto title : {tr(L"Name", L"名称", L"名稱"), tr(L"Type", L"类型", L"類型"), tr(L"Size", L"大小", L"大小")}) {
            LVCOLUMNW col{};
            col.mask = LVCF_TEXT | LVCF_WIDTH | LVCF_FMT;
            col.fmt = i == 2 ? LVCFMT_RIGHT : LVCFMT_LEFT;
            col.pszText = const_cast<wchar_t*>(title);
            col.cx = 100;
            ListView_InsertColumn(list, i, &col);
            ++i;
        }
        hint = control(L"STATIC", tr(L"Read-only APFS preview   ·   Copies file contents only. No Mac tags or permissions.",
            L"APFS 只读预览   ·   仅导出文件内容，不复制 Mac 标签与权限。",
            L"APFS 唯讀預覽   ·   僅匯出檔案內容，不複製 Mac 標籤與權限。"), SS_CENTERIMAGE | SS_ENDELLIPSIS);
        status = control(L"STATIC", L"", SS_CENTERIMAGE | SS_ENDELLIPSIS | SS_NOPREFIX);
        copy = button(Export, tr(L"Export selection…", L"导出所选项…", L"匯出所選項目…"));
        cancel = button(Cancel, tr(L"Cancel", L"取消", L"取消"));
        set_font();
        display();
    }

    void layout() const {
        if (!list) return;
        RECT r{};
        GetClientRect(window, &r);
        const int w = r.right, h = r.bottom;
        auto place = [](HWND c, int x, int y, int width, int height) {
            MoveWindow(c, x, y, std::max(width, 1), std::max(height, 1), TRUE);
        };
        place(image, px(16), px(14), px(122), px(32));
        place(usb, px(146), px(14), px(112), px(32));
        place(choice, px(270), px(17), w - px(414), px(254));
        place(close, w - px(134), px(14), px(118), px(32));
        place(up, px(16), px(56), px(82), px(29));
        place(location, px(112), px(56), w - px(238), px(29));
        place(refresh, w - px(112), px(56), px(96), px(29));
        place(list, px(16), px(96), w - px(32), h - px(192));
        place(hint, px(16), h - px(91), w - px(32), px(28));
        place(status, px(16), h - px(55), w - px(292), px(36));
        place(cancel, w - px(264), h - px(54), px(84), px(34));
        place(copy, w - px(172), h - px(54), px(156), px(34));
        ListView_SetColumnWidth(list, 0, std::max(w - px(361), px(140)));
        ListView_SetColumnWidth(list, 1, px(180));
        ListView_SetColumnWidth(list, 2, px(121));
    }

    int selection() const { return ListView_GetNextItem(list, -1, LVNI_SELECTED); }

    void buttons() {
        const bool idle = !busy();
        EnableWindow(image, idle);
        EnableWindow(usb, idle);
        EnableWindow(choice, loaded() && current->volumes.size() > 1);
        EnableWindow(close, idle && current);
        EnableWindow(refresh, loaded());
        EnableWindow(list, loaded());
        EnableWindow(up, loaded() && current->path != "/");
        EnableWindow(cancel, !idle && !stopped);
        const auto i = selection();
        EnableWindow(copy, loaded() && i >= 0 && static_cast<std::size_t>(i) < current->entries.size() &&
                     current->entries[i].kind != Kind::unsupported && portable_name(current->entries[i].name));
    }

    void display() {
        ListView_SetItemCountEx(list, 0, 0);
        rows.clear();
        labels.clear();
        SendMessageW(choice, CB_RESETCONTENT, 0, 0);
        std::wstring message;
        if (current) {
            for (const auto& v : current->volumes) {
                std::wstring name = wide(v.name);
                if (!v.available()) name += L"  (" + wide(v.unavailable) + L")";
                labels.push_back(std::to_wstring(labels.size() + 1) + L"   " + name);
                SendMessageW(choice, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(labels.back().c_str()));
            }
            SendMessageW(choice, CB_SETCURSEL, current->index, 0);
            for (const auto& item : current->entries) {
                auto type = !portable_name(item.name) ? tr(L"Invalid Windows name", L"Windows 不支持该名称", L"Windows 不支援此名稱")
                    : item.kind == Kind::folder ? tr(L"Folder", L"文件夹", L"資料夾")
                    : item.kind == Kind::file ? tr(L"File", L"文件", L"檔案")
                    : tr(L"Unsupported", L"暂不支持", L"暫不支援");
                rows.push_back({wide(item.name), type, item.kind == Kind::file ? size_text(item.size) : L""});
            }
            ListView_SetItemCountEx(list, static_cast<int>(rows.size()), 0);
            SetWindowTextW(location, (current->source + L"     " + wide(current->path)).c_str());
            message = std::to_wstring(rows.size()) + tr(L" items   ·   Double-click folders to browse", L" 项   ·   双击文件夹浏览", L" 項   ·   按兩下資料夾瀏覽");
        } else {
            SetWindowTextW(location, tr(L"Open a raw image or select an external USB disk",
                L"打开原始镜像或选择外接 USB 硬盘", L"開啟原始映像或選擇外接 USB 磁碟"));
            message = tr(L"Supported: unencrypted APFS data volumes", L"支持未加密的 APFS 普通数据卷", L"支援未加密的 APFS 一般資料卷");
        }
        SetWindowTextW(status, message.c_str());
        buttons();
    }

    void start(Job kind, std::function<void()> run) {
        if (busy()) return;
        job = kind;
        stopped = false; finished = false;
        written = 0; total = 0; checked = 0;
        failure.clear(); outcome.clear();
        if (!SetTimer(window, 1, 125, nullptr)) throw Error("Cannot schedule UI updates");
        try {
            worker = std::thread([this, run = std::move(run)] {
                try { run(); }
                catch (const std::exception& e) { failure = wide(e.what()); }
                catch (...) { failure = L"Unexpected read failure"; }
                finished = true;
            });
        } catch (...) {
            KillTimer(window, 1);
            throw;
        }
        buttons();
        SetWindowTextW(status, kind == Job::copy ? tr(L"Checking output…", L"正在预检导出…", L"正在檢查匯出…")
            : tr(L"Reading…", L"正在读取…", L"正在讀取…"));
    }

    void select(Session& state, std::size_t index) {
        auto v = state.volumes.at(index);
        if (!v.available()) throw Error(v.unavailable);
        auto next = std::make_unique<Reader>(*state.input, v, [this] { check_stop(); });
        Session replacement;
        replacement.reader = std::move(next);
        replacement.navigate("/");
        state.reader = std::move(replacement.reader);
        state.entries = std::move(replacement.entries);
        state.path = "/";
        state.index = index;
    }

    void open(fs::path image_path, std::optional<unsigned> disk = {}) {
        current.reset();
        display();
        start(Job::open, [this, image_path = std::move(image_path), disk] {
            auto next = std::make_unique<Session>();
            next->source = disk ? L"USB " + std::to_wstring(*disk) : image_path.filename().wstring();
            next->input = disk ? open_usb(*disk) : open_image(image_path);
            next->volumes = volumes(*next->input, [this] { check_stop(); });
            auto start_at = std::find_if(next->volumes.begin(), next->volumes.end(), [](const Volume& v) { return v.available(); });
            if (start_at == next->volumes.end()) throw Error(next->volumes.front().unavailable);
            select(*next, static_cast<std::size_t>(start_at - next->volumes.begin()));
            check_stop();
            current = std::move(next);
        });
    }

    void usb_menu() {
        if (disks.empty()) throw Error("No supported USB disks found");
        const auto popup = CreatePopupMenu();
        if (!popup) throw Error("Cannot show disk list");
        for (std::size_t i = 0; i < disks.size(); ++i) {
            auto row = std::wstring(tr(L"USB disk ", L"USB 硬盘 ", L"USB 磁碟 ")) + std::to_wstring(disks[i]);
            AppendMenuW(popup, MF_STRING, i + 1, row.c_str());
        }
        RECT r{};
        GetWindowRect(usb, &r);
        auto selected = TrackPopupMenu(popup, TPM_LEFTALIGN | TPM_TOPALIGN | TPM_RETURNCMD | TPM_NONOTIFY,
                                       r.left, r.bottom, 0, window, nullptr);
        DestroyMenu(popup);
        if (selected > 0 && static_cast<std::size_t>(selected) <= disks.size())
            open({}, disks[static_cast<std::size_t>(selected - 1)]);
    }

    void tick() {
        if (!busy()) return;
        if (!finished) {
            if (job == Job::copy && total && !stopped) {
                const auto text = size_text(written.load()) + L" / " + size_text(total.load()) + L"    " +
                    std::to_wstring(checked.load()) + tr(L" verified", L" 个文件已核对", L" 個檔案已核對");
                SetWindowTextW(status, text.c_str());
            }
            return;
        }
        worker.join();
        KillTimer(window, 1);
        if (closing) { DestroyWindow(window); return; }
        const bool canceled = stopped.exchange(false);
        if (job != Job::copy && job != Job::scan) display();
        else buttons();
        if (!failure.empty()) {
            SetWindowTextW(status, canceled ? tr(L"Canceled", L"已取消", L"已取消")
                                           : tr(L"Operation did not finish", L"操作未完成", L"操作未完成"));
            if (!canceled || job == Job::copy)
                MessageBoxW(window, failure.c_str(), L"Disk Bridge", MB_ICONWARNING);
        } else if (job == Job::scan) {
            SetWindowTextW(status, tr(L"Select an external USB disk", L"请选择外接 USB 硬盘", L"請選擇外接 USB 磁碟"));
            if (!canceled) usb_menu();
        } else if (job == Job::copy) {
            SetWindowTextW(status, tr(L"Copy verified", L"已导出并核对", L"已匯出並核對"));
            MessageBoxW(window, outcome.c_str(), L"Disk Bridge", MB_ICONINFORMATION);
        }
    }

    void cancel_job() {
        stopped = true;
        EnableWindow(cancel, FALSE);
        SetWindowTextW(status, tr(L"Canceling…", L"正在取消…", L"正在取消…"));
    }

    void handle(int id, int notification) {
        if (busy()) {
            if (id == Cancel || id == IDCANCEL) cancel_job();
            return;
        }
        if (id == Image) {
            auto path = choose(window, false);
            if (!path.empty()) open(std::move(path));
        } else if (id == Usb) {
            start(Job::scan, [this] { disks = usb_disks(); });
        } else if (id == CloseSource) {
            current.reset();
            display();
        } else if (loaded()) {
            if (id == Up || id == Refresh) {
                auto path = current->path;
                if (id == Up) path = path.substr(0, std::max<std::size_t>(1, path.rfind('/')));
                start(Job::navigate, [this, path] { current->navigate(path); });
            } else if (id == Choose && notification == CBN_SELCHANGE) {
                auto index = SendMessageW(choice, CB_GETCURSEL, 0, 0);
                if (index >= 0)
                    start(Job::select, [this, index] { select(*current, static_cast<std::size_t>(index)); });
            } else if (id == Export || id == List || id == IDOK) {
                auto i = selection();
                if (i < 0 || static_cast<std::size_t>(i) >= current->entries.size()) return;
                const auto& selected = current->entries[i];
                auto path = current->path;
                if (path != "/") path += '/';
                path += selected.name;
                if (selected.kind == Kind::folder && id != Export) {
                    start(Job::navigate, [this, path] { current->navigate(path); });
                    return;
                }
                if (selected.kind == Kind::unsupported) throw Error(selected.reason);
                if (!portable_name(selected.name)) throw Error("Unsupported Windows name");
                auto parent = choose(window, true);
                if (parent.empty()) return;
                auto dest = parent / dated_folder();
                start(Job::copy, [this, path, dest] {
                    auto count = copy_out(*current->input, *current->reader, path, dest,
                        [this] { check_stop(); }, [this](const Progress& p, const Progress& all) {
                            written = p.bytes; total = all.bytes; checked = p.files;
                        });
                    outcome = std::to_wstring(count.files)
                        + tr(L" files copied and verified.\n\n", L" 个文件已导出并核对。\n\n", L" 個檔案已匯出並核對。\n\n")
                        + dest.wstring();
                });
            }
        }
    }

    LRESULT notify(LPARAM data) {
        auto* msg = reinterpret_cast<NMHDR*>(data);
        if (msg->hwndFrom != list) return 0;
        if (msg->code == LVN_GETDISPINFOW) {
            auto& item = reinterpret_cast<NMLVDISPINFOW*>(data)->item;
            if ((item.mask & LVIF_TEXT) && item.iItem >= 0 && static_cast<std::size_t>(item.iItem) < rows.size()) {
                auto& row = rows[static_cast<std::size_t>(item.iItem)];
                auto& field = item.iSubItem == 0 ? row.name : item.iSubItem == 1 ? row.type : row.size;
                if (item.pszText && item.cchTextMax > 0) lstrcpynW(item.pszText, field.c_str(), item.cchTextMax);
            }
        } else if (msg->code == LVN_ITEMCHANGED) {
            buttons();
        } else if (msg->code == NM_DBLCLK && reinterpret_cast<NMITEMACTIVATE*>(data)->iItem >= 0) {
            handle(List, 0);
        } else if (msg->code == LVN_KEYDOWN) {
            auto key = reinterpret_cast<NMLVKEYDOWN*>(data)->wVKey;
            if (key == VK_RETURN) handle(List, 0);
            if (key == VK_BACK) handle(Up, 0);
        }
        return 0;
    }
};

LRESULT CALLBACK procedure(HWND h, UINT event, WPARAM wp, LPARAM lp) {
    auto* ui = reinterpret_cast<Browser*>(GetWindowLongPtrW(h, GWLP_USERDATA));
    if (event == WM_NCCREATE) {
        ui = static_cast<Browser*>(reinterpret_cast<CREATESTRUCTW*>(lp)->lpCreateParams);
        ui->window = h;
        SetWindowLongPtrW(h, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(ui));
    }
    if (!ui) return DefWindowProcW(h, event, wp, lp);
    try {
        switch (event) {
        case WM_CREATE: ui->init(); ui->layout(); return 0;
        case WM_SIZE: ui->layout(); return 0;
        case WM_GETMINMAXINFO:
            reinterpret_cast<MINMAXINFO*>(lp)->ptMinTrackSize = {ui->px(680),ui->px(420)};
            return 0;
        case WM_DPICHANGED: {
            ui->dpi = HIWORD(wp);
            ui->set_font();
            const auto* r = reinterpret_cast<RECT*>(lp);
            SetWindowPos(h, nullptr, r->left, r->top, r->right - r->left, r->bottom - r->top, SWP_NOZORDER | SWP_NOACTIVATE);
            ui->layout();
            return 0;
        }
        case WM_NOTIFY: return ui->notify(lp);
        case WM_COMMAND: ui->handle(LOWORD(wp), HIWORD(wp)); return 0;
        case WM_TIMER: ui->tick(); return 0;
        case WM_CLOSE:
            if (ui->busy()) { ui->closing = true; ui->cancel_job(); }
            else DestroyWindow(h);
            return 0;
        case WM_DESTROY: PostQuitMessage(0); return 0;
        default: return DefWindowProcW(h, event, wp, lp);
        }
    } catch (const std::exception& ex) {
        MessageBoxW(h, wide(ex.what()).c_str(), L"Disk Bridge", MB_ICONWARNING);
        return event == WM_CREATE ? -1 : 0;
    }
}

int start_browser(HINSTANCE instance, int show) {
    INITCOMMONCONTROLSEX controls{sizeof(INITCOMMONCONTROLSEX), ICC_LISTVIEW_CLASSES};
    if (!InitCommonControlsEx(&controls)) return 1;
    WNDCLASSEXW wc{};
    wc.cbSize = sizeof(wc);
    wc.lpfnWndProc = procedure;
    wc.hInstance = instance;
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wc.hIcon = LoadIconW(instance, MAKEINTRESOURCEW(1));
    if (!wc.hIcon) wc.hIcon = LoadIconW(nullptr, IDI_APPLICATION);
    wc.hbrBackground = GetSysColorBrush(COLOR_BTNFACE);
    wc.lpszClassName = L"DiskBridge.APFS.Browser";
    if (!RegisterClassExW(&wc)) return 1;
    Browser app;
    app.dpi = GetDpiForSystem();
    auto wnd = CreateWindowExW(WS_EX_CONTROLPARENT, wc.lpszClassName, L"Disk Bridge  |  APFS",
        WS_OVERLAPPEDWINDOW, CW_USEDEFAULT, CW_USEDEFAULT, app.px(900), app.px(610),
        nullptr, nullptr, instance, &app);
    if (!wnd) return 1;
    ShowWindow(wnd, show);
    MSG msg{};
    BOOL got;
    while ((got = GetMessageW(&msg, nullptr, 0, 0)) > 0) {
        if (IsDialogMessageW(wnd, &msg)) continue;
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }
    return got == 0 ? static_cast<int>(msg.wParam) : 1;
}
} // namespace
} // namespace diskbridge::app

int WINAPI wWinMain(HINSTANCE instance, HINSTANCE, PWSTR, int show) {
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    if (FAILED(CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE))) return 1;
    const int code = diskbridge::app::start_browser(instance, show);
    CoUninitialize();
    return code;
}
