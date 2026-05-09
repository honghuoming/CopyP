#pragma once

#include "../core/ClipItem.h"

#include <windows.h>

#include <functional>
#include <string>
#include <vector>

namespace copyp {

class HistoryStore;
class TagStore;
struct Settings;

// Self-drawn popup window: search box + dynamic tag tabs + virtual list + footer.
class MainWindow {
public:
    struct Callbacks {
        std::function<void(const ClipItem&)>            on_paste;
        std::function<void(uint64_t)>                   on_remove;
        std::function<void()>                           on_open_settings;
        std::function<uint32_t(const std::wstring&)>    on_create_tag;     // returns new id
        std::function<void(uint32_t, const std::wstring&)> on_rename_tag;
        std::function<void(uint32_t)>                   on_delete_tag;
        std::function<void(uint64_t, uint32_t)>         on_assign_tag;
        std::function<void(uint64_t, uint32_t)>         on_unassign_tag;
        std::function<void(uint32_t, uint32_t)>         on_set_tag_color;  // (tag_id, encoded color)
    };

    MainWindow();
    ~MainWindow();

    bool Create(HINSTANCE hi, HistoryStore* store, TagStore* tags,
                int width, int height);
    void SetSettings(const Settings* s) { settings_ = s; }
    void Show(HWND prev_foreground);
    void Hide();
    void Resize(int width, int height);
    HWND Hwnd() const { return hwnd_; }

    void Refresh();  // re-pull snapshot from store

    void SetCallbacks(Callbacks cb) { cb_ = std::move(cb); }

private:
    static LRESULT CALLBACK WndProc(HWND, UINT, WPARAM, LPARAM);
    static LRESULT CALLBACK SearchProc(HWND, UINT, WPARAM, LPARAM, UINT_PTR, DWORD_PTR);

    LRESULT  Handle(UINT msg, WPARAM wp, LPARAM lp);
    void     Layout();
    void     Paint(HDC dc);
    void     PaintTabs(HDC dc, RECT area);
    void     PaintList(HDC dc, RECT area);
    void     PaintFooter(HDC dc, RECT area);
    void     UpdateSnapshot();
    int      HitTestRow(POINT pt) const;
    // Returns the encoded tab id at pt: 0 = "全部", >0 = tag id, -2 = "+",
    // or -1 if pt is outside any tab. The tab geometry is precomputed during
    // PaintTabs into tab_hits_.
    int      HitTestTab(POINT pt) const;
    void     ScrollBy(int delta);
    void     EnsureSelectionVisible();
    void     CommitSelected();
    void     CycleFilter(int dir);              // +1 = right, -1 = left
    void     ShowRowContextMenu(int row, POINT screen_pt);
    void     ShowTabContextMenu(uint32_t tag_id, POINT screen_pt);
    void     PromptCreateTag();
    void     PromptRenameTag(uint32_t tag_id);
    void     ConfirmDeleteTag(uint32_t tag_id);
    void     PromptTagColor(uint32_t tag_id);
    // True if the currently-pressed key (vk + live modifier state) matches a
    // configured (mods, vk) shortcut. Used for the prev/next-tab in-window
    // hotkeys, which are configurable via Settings::tab_prev_/tab_next_*.
    bool     MatchesShortcut(WPARAM vk, UINT mods, UINT target_vk) const;
    HBITMAP  GetThumbnail(const ClipItem& it, int max_w, int max_h);
    void     EvictThumbnails();

    HINSTANCE     hinst_       = nullptr;
    HWND          hwnd_        = nullptr;
    HWND          search_      = nullptr;
    HWND          prev_fg_     = nullptr;
    HistoryStore* store_       = nullptr;
    TagStore*     tags_        = nullptr;
    const Settings* settings_  = nullptr;
    Callbacks     cb_;

    HFONT         font_text_   = nullptr;
    HFONT         font_dim_    = nullptr;
    HFONT         font_tab_    = nullptr;
    UINT          dpi_         = 96;

    RECT          rc_search_{};
    RECT          rc_tabs_{};
    RECT          rc_list_{};
    RECT          rc_footer_{};

    uint32_t      active_tag_  = 0;     // 0 = "全部", otherwise TagStore id
    std::wstring  query_;
    std::vector<ClipItem> view_;
    int           selected_    = 0;
    int           scroll_y_    = 0;     // pixels
    int           hover_row_   = -1;

    // Tab hit-test cache, populated each PaintTabs. Each entry is (rect, id),
    // where id matches the encoding documented on HitTestTab.
    struct TabHit { RECT r; int id; };
    mutable std::vector<TabHit> tab_hits_;

    // Line layout for the list area: a flat list mixing date-group headers
    // and rows. Built each PaintList from view_, then reused by HitTestRow
    // and EnsureSelectionVisible to translate between row indices and y.
    struct LineEntry {
        int  kind;        // 0 = header, 1 = row
        int  y;           // y relative to list content (pre-scroll)
        int  h;
        int  row_index;   // index into view_, -1 if header
    };
    mutable std::vector<LineEntry> lines_;
    mutable int                    lines_total_h_ = 0;
    void RebuildLines() const;

    // Thumbnail cache for image rows: id → HBITMAP. Bounded by EvictThumbnails.
    std::vector<std::pair<uint64_t, HBITMAP>> thumb_cache_;
};

}  // namespace copyp
