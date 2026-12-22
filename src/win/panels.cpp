#include "panels.h"
#include "resource.h"
#include "surface.h"
#include "text.h"

#include <algorithm>
#include <commctrl.h>
#include <richedit.h>

namespace paperly {
namespace {
std::wstring wide(const std::u16string& s) { return {s.begin(),s.end()}; }

std::wstring paragraph(const EditorDocument& doc, int pos, int limit = editorLimit) {
    const auto i = doc.blockAt(pos);
    const auto start = doc.start(i);
    const auto end = doc.start(i+1) - (i+1 < doc.blocks().size() ? 1 : 0);
    return wide(doc.text().substr(start,std::min(end-start,limit)));
}

template<class T>
T& context(HWND dialog, UINT message, LPARAM value) {
    if (message == WM_INITDIALOG) SetWindowLongPtrW(dialog,DWLP_USER,value);
    return *reinterpret_cast<T*>(GetWindowLongPtrW(dialog,DWLP_USER));
}

struct Prompt {
    const wchar_t *caption, *label;
    std::wstring value;
    bool optional;
    int limit;
};

INT_PTR CALLBACK promptProc(HWND dialog, UINT message, WPARAM command, LPARAM value) {
    if (message != WM_INITDIALOG && message != WM_COMMAND) return FALSE;
    auto& p = context<Prompt>(dialog,message,value);
    if (message == WM_INITDIALOG) {
        SetWindowTextW(dialog,p.caption);
        SetDlgItemTextW(dialog,IDC_INSTRUCTION,p.label);
        SendDlgItemMessageW(dialog,IDC_NAME,EM_SETLIMITTEXT,p.limit,0);
        SetDlgItemTextW(dialog,IDC_NAME,p.value.c_str());
        return TRUE;
    }
    if (LOWORD(command) == IDOK) {
        wchar_t text[514]{};
        GetDlgItemTextW(dialog,IDC_NAME,text,514);
        if (!p.optional && !meaningful(text)) {
            SetFocus(GetDlgItem(dialog,IDC_NAME));
            MessageBeep(MB_ICONWARNING);
            return TRUE;
        }
        p.value = meaningful(text) ? text : L"";
    } else if (LOWORD(command) != IDCANCEL) return FALSE;
    EndDialog(dialog,LOWORD(command));
    return TRUE;
}

struct Move {
    std::vector<Notebook> books;
    NoteId target{};
    bool overrideStyle{};
};

INT_PTR CALLBACK moveProc(HWND dialog, UINT message, WPARAM command, LPARAM value) {
    if (message != WM_INITDIALOG && message != WM_COMMAND) return FALSE;
    auto& m = context<Move>(dialog,message,value);
    auto list = GetDlgItem(dialog,IDC_DESTINATION);
    if (message == WM_INITDIALOG) {
        for (const auto& book : m.books)
            SendMessageW(list,CB_ADDSTRING,0,reinterpret_cast<LPARAM>(fromUtf8(book.title).c_str()));
        SendMessageW(list,CB_SETCURSEL,0,0);
    } else if (LOWORD(command) == IDOK || LOWORD(command) == IDCANCEL) {
        EndDialog(dialog,LOWORD(command));
        return TRUE;
    } else if (HIWORD(command) != CBN_SELCHANGE) return FALSE;
    const auto& book = m.books[SendMessageW(list,CB_GETCURSEL,0,0)];
    m.target = book.id;
    const auto& style = book.defaults;
    const wchar_t* faces[]{L"Segoe UI",L"Segoe Print",L"Consolas",L""};
    const wchar_t* inks[]{L"automatic",L"blue",L"green",L"plum"};
    const std::wstring face = style.face == Face::personal ? fromUtf8(style.family) : faces[static_cast<int>(style.face)];
    auto preview = face + L" • " + inks[static_cast<int>(style.ink)] + (style.ruled ? L" • ruled" : L" • plain");
    preview += style.cursive ? L" • cursive titles" : L"";
    if (m.overrideStyle) preview += L"\nThis note keeps its own appearance.";
    SetDlgItemTextW(dialog,IDC_PREVIEW,preview.c_str());
    return TRUE;
}

struct Review {
    const EditorDocument& doc;
    std::vector<Annotation> questions{};
    std::size_t index{};
};

INT_PTR CALLBACK reviewProc(HWND dialog, UINT message, WPARAM command, LPARAM value) {
    if (message != WM_INITDIALOG && message != WM_COMMAND) return FALSE;
    auto& r = context<Review>(dialog,message,value);
    if (message == WM_INITDIALOG) {
        SendDlgItemMessageW(dialog,IDC_ANSWER,EM_SETLIMITTEXT,editorLimit,0);
        nameControl(GetDlgItem(dialog,IDC_PROMPT),L"Question");
        nameControl(GetDlgItem(dialog,IDC_ANSWER),L"Answer");
    } else switch (LOWORD(command)) {
    case IDCANCEL: EndDialog(dialog,IDCANCEL); return TRUE;
    case IDC_FORWARD: r.index = (r.index+1)%r.questions.size(); break;
    case IDC_BACK: r.index = (r.index+r.questions.size()-1)%r.questions.size(); break;
    case IDC_REVEAL:
        SetDlgItemTextW(dialog,IDC_ANSWER,paragraph(r.doc,r.questions[r.index].at).c_str());
        SetFocus(GetDlgItem(dialog,IDC_ANSWER));
        return TRUE;
    default: return FALSE;
    }
    const auto heading = L"Revision mode   " + std::to_wstring(r.index+1) + L" / " + std::to_wstring(r.questions.size());
    SetWindowTextW(dialog,heading.c_str());
    SetDlgItemTextW(dialog,IDC_PROMPT,fromUtf8(r.questions[r.index].label).c_str());
    SetDlgItemTextW(dialog,IDC_ANSWER,L"");
    SetFocus(GetDlgItem(dialog,IDC_REVEAL));
    return FALSE;
}

int combo(HWND control) { return static_cast<int>(SendMessageW(control,CB_GETCURSEL,0,0)); }
void option(HWND control, const wchar_t* text) {
    SendMessageW(control,CB_ADDSTRING,0,reinterpret_cast<LPARAM>(text));
}
}

std::optional<std::string> ask(HWND owner, const wchar_t* caption, const wchar_t* label,
                               const std::string& initial, bool optional, int limit) {
    Prompt p{caption,label,fromUtf8(initial),optional,limit};
    if (DialogBoxParamW(GetModuleHandleW(nullptr),MAKEINTRESOURCEW(IDD_NAME),owner,promptProc,
                        reinterpret_cast<LPARAM>(&p)) == IDOK) return toUtf8(p.value);
    return {};
}

NoteId chooseDestination(HWND owner, const std::vector<Notebook>& books, const Note& current) {
    Move m;
    m.overrideStyle = current.appearance.has_value();
    for (const auto& b : books) if (b.id != current.notebook) m.books.push_back(b);
    if (m.books.empty()) {
        MessageBoxW(owner,L"Create another notebook first.",L"Move note",MB_OK);
        return 0;
    }
    return DialogBoxParamW(GetModuleHandleW(nullptr),MAKEINTRESOURCEW(IDD_MOVE),owner,moveProc,
                           reinterpret_cast<LPARAM>(&m)) == IDOK ? m.target : 0;
}

void review(HWND owner, const EditorDocument& document) {
    Review r{document};
    for (const auto& a : document.annotations()) if (a.question && a.at >= 0) r.questions.push_back(a);
    if (r.questions.empty()) {
        MessageBoxW(owner,L"Add or reattach a question to begin.",L"Revision mode",MB_OK);
        return;
    }
    DialogBoxParamW(GetModuleHandleW(nullptr),MAKEINTRESOURCEW(IDD_REVIEW),owner,reviewProc,
                    reinterpret_cast<LPARAM>(&r));
}

Panels::~Panels() {
    {
        std::lock_guard lock(mutex_);
        stopping_ = true;
        ++serial_;
    }
    ready_.notify_one();
    if (reader_.joinable()) reader_.join();
}

void Panels::create(HWND owner, const std::filesystem::path& directory) {
    if (owner_) return;
    owner_ = owner;
    directory_ = directory;
    auto add = [&](UINT id, const wchar_t* kind, const wchar_t* label, DWORD style) {
        const auto child = CreateWindowExW(0,kind,label,WS_CHILD|WS_CLIPSIBLINGS|style,0,0,0,0,owner,
            reinterpret_cast<HMENU>(static_cast<UINT_PTR>(id)),GetModuleHandleW(nullptr),nullptr);
        if (!child) throw std::runtime_error("Panel control creation failed");
        (id >= marksList && id <= studyInfo ? study_ : navigation_).push_back(child);
        return child;
    };
    const auto dropdown = WS_TABSTOP|CBS_DROPDOWNLIST|WS_VSCROLL;
    const auto list = WS_BORDER|WS_TABSTOP|WS_HSCROLL|WS_VSCROLL|LBS_NOTIFY|LBS_NOINTEGRALHEIGHT;
    nameControl(add(booksBox,L"COMBOBOX",L"",dropdown),L"Notebook or recent notes");
    add(bookMenu,L"BUTTON",L"Manage",WS_TABSTOP);
    const auto search = add(searchBox,L"EDIT",L"",WS_BORDER|WS_TABSTOP|ES_AUTOHSCROLL);
    SendMessageW(search,EM_SETLIMITTEXT,512,0);
    SendMessageW(search,EM_SETCUEBANNER,TRUE,reinterpret_cast<LPARAM>(L"Search notes"));
    nameControl(search,L"Search notes");
    const auto mode = add(modeBox,L"COMBOBOX",L"",dropdown);
    nameControl(mode,L"Search mode");
    for (auto s : {L"Words",L"Prefix",L"Literal (slow)"}) option(mode,s);
    SendMessageW(mode,CB_SETCURSEL,0,0);
    const auto scope = add(scopeBox,L"COMBOBOX",L"",dropdown);
    nameControl(scope,L"Search within");
    for (auto s : {L"Both",L"Titles",L"Body"}) option(scope,s);
    SendMessageW(scope,CB_SETCURSEL,0,0);
    nameControl(add(resultsList,L"LISTBOX",L"",list),L"Notes and search results");
    add(matchInfo,L"STATIC",L"",SS_NOPREFIX|SS_ENDELLIPSIS);
    add(previousHits,L"BUTTON",L"Back",WS_TABSTOP);
    add(nextHits,L"BUTTON",L"Next",WS_TABSTOP);
    add(openHit,L"BUTTON",L"Open",WS_TABSTOP);
    add(newPage,L"BUTTON",L"New note",WS_TABSTOP);
    add(hideLibrary,L"BUTTON",L"Hide",WS_TABSTOP);
    add(studyInfo,L"STATIC",L"",SS_NOPREFIX);
    nameControl(add(marksList,L"LISTBOX",L"",list),L"Headings, ribbons and margin questions");
    add(gotoMark,L"BUTTON",L"Go to",WS_TABSTOP);
    add(reattach,L"BUTTON",L"Reattach",WS_TABSTOP);
    add(removeMark,L"BUTTON",L"Remove",WS_TABSTOP);
    add(panelClose,L"BUTTON",L"Close",WS_TABSTOP);
    for (auto id : {marksList,resultsList}) SendMessageW(item(id),LB_SETHORIZONTALEXTENT,1200,0);
}

void Panels::font(HFONT font) {
    for (auto group : {&navigation_,&study_}) for (auto child : *group)
        SendMessageW(child,WM_SETFONT,reinterpret_cast<WPARAM>(font),TRUE);
}

void Panels::layout(int width, int height, bool normal) {
    left = right = 0;
    if (!owner_) return;
    const auto dpi = GetDpiForWindow(owner_);
    auto d = [dpi](int n) { return MulDiv(n,dpi,96); };
    const bool showStudy = normal && studying;
    const bool show = navigation && normal && (drawer || (sidebar && width >= d(720))) && (!showStudy || width >= d(1000));
    for (auto child : navigation_) ShowWindow(child,show ? SW_SHOWNA : SW_HIDE);
    for (auto child : study_) ShowWindow(child,showStudy && navigation ? SW_SHOWNA : SW_HIDE);
    auto place = [&](UINT id, int x, int y, int w, int h) { MoveWindow(item(id),x,y,w,h,TRUE); };
    if (show) {
        left = d(232);
        int x = d(10), w = left - 2*x, gap = d(4), row = d(29);
        const bool small = height < d(310);
        const int bottom = height - d(6) - row;
        const int listTop = d(105);
        const int listEnd = bottom - row - gap*2 - (small ? 0 : d(64));
        place(booksBox,x,d(8),w-d(76),d(280));
        place(bookMenu,x+w-d(72),d(6),d(72),row);
        place(searchBox,x,d(39),w,d(26));
        place(modeBox,x,d(71),d(126),d(140));
        place(scopeBox,x+d(130),d(71),w-d(130),d(140));
        place(resultsList,x,listTop,w,std::max(d(24),listEnd-listTop));
        place(matchInfo,x,listEnd+gap,w,small ? 0 : d(60));
        place(previousHits,x,bottom-row-gap,d(64),row);
        place(nextHits,x+d(68),bottom-row-gap,d(64),row);
        place(openHit,x+d(136),bottom-row-gap,w-d(136),row);
        place(newPage,x,bottom,w-d(80),row);
        place(hideLibrary,x+w-d(76),bottom,d(76),row);
    }
    if (showStudy) {
        if (!navigation) {
            right = std::min(d(320),width);  // chrome=new draws StudyView here (U5).
            return;
        }
        right = d(192);
        int x = width - right + d(6), w = right - d(14), half = (w-d(4))/2;
        place(studyInfo,x,top+d(10),w,d(29));
        place(marksList,x,top+d(44),w,height-top-d(120));
        place(gotoMark,x,height-d(70),half,d(29));
        place(reattach,x+half+d(4),height-d(70),half,d(29));
        place(removeMark,x,height-d(36),half,d(29));
        place(panelClose,x+half+d(4),height-d(36),half,d(29));
        EnableWindow(item(reattach),!showingOutline);
        EnableWindow(item(removeMark),!showingOutline);
    }
}

void Panels::run() {
    for (;;) {
        LibraryQuery request;
        std::uint64_t serial;
        {
            std::unique_lock lock(mutex_);
            ready_.wait(lock,[&] { return stopping_ || pending_; });
            if (stopping_) return;
            request = std::move(*pending_);
            pending_.reset();
            serial = serial_;
        }
        std::optional<Page> result;
        try {
            result = browse(directory_,request,[&] { return serial != serial_; },[&](int count,int found) {
                PostMessageW(owner_,scanMessage,serial,MAKELPARAM(std::min(count/512,65535),found));
            });
        } catch (...) {
            // An interrupted SQLite statement also ends here. Only a current error is visible.
        }
        std::lock_guard lock(mutex_);
        if (serial != serial_) continue;
        completedSerial_ = serial;
        completed_ = std::move(result);
        PostMessageW(owner_,pageMessage,0,0);
    }
}

void Panels::cancel() {
    if (!owner_) return;
    std::lock_guard lock(mutex_);
    ++serial_;
    pending_.reset();
    completed_.reset();
    completedSerial_ = 0;
    valid_ = false;
    extending_ = refilling_ = false;
}

bool Panels::extend() {
    if (!owner_ || blocked || !valid_ || extending_ || refilling_ || !page.more || page.hits.empty() ||
        !query.text.empty()) return false;
    auto next = query;
    next.after = page.hits.back().cursor;
    next.limit = 50;
    next.counts = false;
    follow(std::move(next));
    extending_ = true;
    return true;
}

bool Panels::refill(std::size_t from) {
    if (!owner_ || blocked || !valid_ || extending_ || refilling_ || from >= page.hits.size() ||
        !query.text.empty() || !query.details) return false;
    auto next = query;
    next.after = from ? page.hits[from - 1].cursor : Cursor{};
    next.limit = 50;
    next.counts = false;
    follow(std::move(next));
    refilling_ = true;
    refillAt_ = from;
    return true;
}

void Panels::follow(LibraryQuery next) {
    {
        std::lock_guard lock(mutex_);
        ++serial_;
        pending_ = std::move(next);
        completed_.reset();
        completedSerial_ = 0;
    }
    if (!reader_.joinable()) reader_ = std::thread([this] { run(); });
    ready_.notify_one();
}

void Panels::trim(std::size_t from, std::size_t to) {
    if (navigation) return;
    for (std::size_t i = 0; i < page.hits.size(); ++i) {
        if (i >= from && i < to) continue;
        auto& h = page.hits[i];
        if (!h.detailed || h.snippet.empty()) continue;
        std::u16string{}.swap(h.snippet);
        h.detailed = false;
    }
}

int Panels::current() const {
    return navigation ? static_cast<int>(SendMessageW(item(resultsList),LB_GETCURSEL,0,0)) : cursor_;
}

void Panels::setCurrent(int index) {
    if (navigation) SendMessageW(item(resultsList),LB_SETCURSEL,index,0);
    else cursor_ = index;
}

// Grow the loaded rows no further than the place's known note count, so a list scrolled
// to its end carries no spare capacity. Doubling past 10,000 rows would leave ~1.7 MiB unused.
void Panels::reserveFor(std::size_t incoming) {
    const auto need = page.hits.size() + incoming;
    if (need <= page.hits.capacity()) return;
    std::size_t known = 0;
    if (query.notebook < 0) known = static_cast<std::size_t>(page.trashed);
    else if (query.notebook == 0) known = static_cast<std::size_t>(query.ribbons ? page.marked : page.total);
    else for (const auto& [book, notes] : page.counts) if (book == query.notebook) known = static_cast<std::size_t>(notes);
    auto target = std::max(need, page.hits.capacity() * 2);
    if (known >= need) target = std::min(target, known);
    page.hits.reserve(target);
}

int Panels::chosen() const {
    const auto i = current();
    return valid_ && i >= 0 && i < static_cast<int>(page.hits.size()) ? i : -1;
}

void Panels::choose(int index) {
    if (!valid_ || index < 0 || index >= static_cast<int>(page.hits.size())) return;
    setCurrent(index);
}

void Panels::info(const std::wstring& message) { SetWindowTextW(item(matchInfo),message.c_str()); }

void Panels::refresh(bool reset) {
    if (!owner_) return;
    if (!navigation) {
        // Scrolling replaces paging: reload as many rows as are loaded, from the top.
        const bool same = valid_ && pageBook_ == place();
        query.limit = same ? static_cast<unsigned>(std::clamp<std::size_t>(page.hits.size(), 50, 1000)) : 50;
        reset = true;
    }
    cancel();
    if (reset) {
        cursors_.clear();
        query.after = {};
    }
    SendMessageW(item(resultsList),LB_RESETCONTENT,0,0);
    cursor_ = -1;
    info(query.mode == SearchMode::literal && !query.text.empty() ? L"Scanning… Partial results" : L"Searching…");
    if (blocked) return;
    if (!reader_.joinable()) reader_ = std::thread([this] { run(); });
    {
        std::lock_guard lock(mutex_);
        pending_ = query;
    }
    ready_.notify_one();
}

void Panels::progress(WPARAM generation, LPARAM counts) {
    if (generation != serial_ || valid_) return;
    info(L"Partial • " + std::to_wstring(LOWORD(counts)*512) + L" scanned, " +
         std::to_wstring(HIWORD(counts)) + L" found");
}

const Notebook* Panels::book(NoteId id) const {
    for (const auto& b : page.books) if (b.id == id) return &b;
    return nullptr;
}

void Panels::populateBooks() {
    const auto box = item(booksBox);
    updating_ = true;
    SendMessageW(box,CB_RESETCONTENT,0,0);
    option(box,L"All • Recent");
    option(box,L"Trash");
    int index = query.notebook < 0 ? 1 : 0;
    int i = 2;
    for (const auto& b : page.books) {
        option(box,fromUtf8(b.title).c_str());
        if (b.id == query.notebook) index = i;
        ++i;
    }
    SendMessageW(box,CB_SETCURSEL,index,0);
    SetWindowTextW(item(openHit),query.notebook < 0 ? L"Restore" : L"Open");
    updating_ = false;
}

bool Panels::receive() {
    {
        std::lock_guard lock(mutex_);
        if (!completedSerial_ || completedSerial_ != serial_) return false;
        completedSerial_ = 0;
        if (!completed_) {
            extending_ = refilling_ = false;
            info(L"Search failed. Change the query to retry.");
            return false;
        }
        if (extending_) {
            // Append the next rows; the books, counts and selection stay.
            extending_ = false;
            auto list = item(resultsList);
            if (navigation) for (const auto& h : completed_->hits) {
                const std::wstring label = h.title.empty() ? L"Untitled" : fromUtf8(h.title);
                SendMessageW(list,LB_ADDSTRING,0,reinterpret_cast<LPARAM>(label.c_str()));
            }
            reserveFor(completed_->hits.size());
            page.hits.insert(page.hits.end(),std::make_move_iterator(completed_->hits.begin()),
                             std::make_move_iterator(completed_->hits.end()));
            page.more = completed_->more;
            completed_.reset();
            return true;
        }
        if (refilling_) {
            // Put the snippets back on the rows they came from. A row that moved since stops the
            // merge; marking the rest done avoids asking again until the next refresh replaces them.
            refilling_ = false;
            auto at = refillAt_;
            bool same = true;
            for (auto& fresh : completed_->hits) {
                if (at >= page.hits.size()) break;
                auto& row = page.hits[at++];
                same = same && row.note == fresh.note;
                if (same) {
                    row.snippet = std::move(fresh.snippet);
                    row.edited = std::move(fresh.edited);
                    row.ribbons = fresh.ribbons;
                    row.questions = fresh.questions;
                    row.pinned = fresh.pinned;
                }
                row.detailed = true;
            }
            completed_.reset();
            return true;
        }
        page = std::move(*completed_);
        pageBook_ = place();
    }
    populateBooks();
    if (query.notebook > 0 && !book(query.notebook)) {
        selectBook(0);
        return false;
    }
    auto list = item(resultsList);
    SendMessageW(list,WM_SETREDRAW,FALSE,0);
    int i{}, index{};
    for (const auto& h : page.hits) {
        if (navigation) {
            std::wstring label = h.title.empty() ? L"Untitled" : fromUtf8(h.title);
            if (query.notebook <= 0) label += L"  •  " + fromUtf8(h.book);
            if (!h.excerpt.empty()) label += L"  —  " + wide(h.excerpt);
            SendMessageW(list,LB_ADDSTRING,0,reinterpret_cast<LPARAM>(label.c_str()));
        }
        if (h.note == active && query.text.empty()) index = i;
        ++i;
    }
    setCurrent(page.hits.empty() ? -1 : index);
    SendMessageW(list,WM_SETREDRAW,TRUE,0);
    if (!left) ShowWindow(list,SW_HIDE);
    InvalidateRect(list,nullptr,TRUE);
    EnableWindow(item(previousHits),!cursors_.empty());
    EnableWindow(item(nextHits),page.more);
    EnableWindow(item(openHit),!page.hits.empty());
    valid_ = true;
    describe();
    return true;
}

// Keep the live page selectable across switches. The next mutation or
// query still refreshes it through the reader's generation check.
bool Panels::selectActive() {
    if (!valid_ || query.notebook < 0) return false;
    if (!query.text.empty()) return true;
    for (std::size_t i = 0; i < page.hits.size(); ++i) {
        if (page.hits[i].note != active) continue;
        setCurrent(static_cast<int>(i));
        describe();
        return true;
    }
    return false;
}

std::optional<Hit> Panels::selected() const {
    const auto i = static_cast<std::size_t>(current());
    if (!valid_ || i >= page.hits.size()) return {};
    return page.hits[i];
}

void Panels::describe() {
    if (const auto h = selected()) {
        auto detail = fromUtf8(h->book);
        if (!h->excerpt.empty()) detail += (h->block ? L" • Text\n" : L" • Title\n") + wide(h->excerpt);
        else detail += L" • Page " + std::to_wstring(cursors_.size()+1) + L"\n" + fromUtf8(h->title);
        info(detail);
    } else if (query.text.empty()) info(query.notebook < 0 ? L"Trash is empty" : L"No notes here. Choose New note.");
    else info(L"No matches. Try Both or Literal (slow).");
}

void Panels::selectBook(NoteId id) {
    if (!owner_) return;
    query.ribbons = id == ribbonsPlace;
    query.notebook = query.ribbons ? 0 : id;
    populateBooks();
    refresh();
}

void Panels::focusSearch(NoteId notebook) {
    selectBook(notebook);
    SetFocus(item(searchBox));
    SendMessageW(item(searchBox),EM_SETSEL,0,-1);
}

bool Panels::command(UINT id, UINT event) {
    if (!owner_ || updating_) return false;
    if (id == resultsList && event == LBN_SELCHANGE) describe();
    else if (id == searchBox && event == EN_CHANGE) {
        wchar_t value[513]{};
        GetWindowTextW(item(searchBox),value,513);
        query.text = toUtf8(value);
        refresh();
    } else if (id == modeBox && event == CBN_SELCHANGE) {
        query.mode = static_cast<SearchMode>(combo(item(id)));
        refresh();
    } else if (id == scopeBox && event == CBN_SELCHANGE) {
        query.scope = static_cast<Scope>(combo(item(id)));
        refresh();
    } else if (id == booksBox && event == CBN_SELCHANGE) {
        const int i = combo(item(id));
        if (i >= 0) selectBook(i < 2 ? -i : page.books.at(i-2).id);
    } else if (id == previousHits && !cursors_.empty()) {
        query.after = cursors_.back();
        cursors_.pop_back();
        refresh(false);
    } else if (id == nextHits && valid_ && page.more) {
        cursors_.push_back(query.after);
        query.after = page.hits.back().cursor;
        refresh(false);
    } else return false;
    return true;
}

bool Panels::searching() const { return owner_ && GetFocus() == item(searchBox); }
bool Panels::inStudy() const { return std::ranges::find(study_,GetFocus()) != study_.end(); }
bool Panels::hasFocus() const { return std::ranges::find(navigation_,GetFocus()) != navigation_.end(); }

bool Panels::keyboard(const MSG& m) {
    if (!owner_ || m.message != WM_KEYDOWN) return false;
    if (searching() && (m.wParam == VK_INSERT || m.wParam == VK_DELETE)) {
        TranslateMessage(&m);
        DispatchMessageW(&m);
        return true;
    }
    const auto focus = GetFocus();
    if (m.wParam == VK_RETURN && (searching() || focus == item(resultsList) || focus == item(marksList))) {
        SendMessageW(owner_,WM_COMMAND,focus == item(marksList) ? gotoMark : openHit,0);
        return true;
    }
    if (searching() && m.wParam == VK_DOWN) {
        SetFocus(item(resultsList));
        return true;
    }
    if (focus == item(modeBox) || focus == item(booksBox) || focus == item(scopeBox)) {
        if (m.wParam == VK_RETURN || (m.wParam == VK_ESCAPE && SendMessageW(focus,CB_GETDROPPEDSTATE,0,0))) {
            DispatchMessageW(&m);
            return true;
        }
    }
    return false;
}

void Panels::dismiss() {
    drawer = studying = false;
    if (!query.text.empty()) SetWindowTextW(item(searchBox),L"");
}

// Reuse native buttons only for annotated lines in the viewport. The panel
// lists every attachment, including multiple annotations on the same line.
void Panels::margin(HWND editor, const EditorDocument& doc, bool visible, HFONT font) {
    if (!owner_) return;
    std::size_t used{};
    if (visible && !doc.annotations().empty()) {
        RECT bounds{};
        GetWindowRect(editor,&bounds);
        MapWindowPoints(nullptr,owner_,reinterpret_cast<POINT*>(&bounds),2);
        // chrome=new (U3) draws 28 DIP chips in the left margin; classic keeps its flat R and ? buttons.
        const bool chips = !navigation;
        const auto side = MulDiv(chips ? 28 : 20,GetDpiForWindow(owner_),96);
        const auto gap = chips ? MulDiv(4,GetDpiForWindow(owner_),96) : 1;
        const auto top = topAnchor(editor);
        std::vector<LONG> rows;
        int index = -1;
        for (const auto& a : doc.annotations()) {
            ++index;
            if (a.at < 0 || a.at < top || used >= 128) continue;
            POINTL pt{};
            SendMessageW(editor,EM_POSFROMCHAR,reinterpret_cast<WPARAM>(&pt),a.at);
            if (pt.y < 0 || pt.y+side > bounds.bottom-bounds.top ||
                std::ranges::any_of(rows,[&](LONG y){ return std::abs(y-pt.y) < side; })) continue;
            rows.push_back(pt.y);
            if (used == markers_.size()) {
                const auto button = CreateWindowExW(0,L"BUTTON",L"",WS_CHILD|(chips ? BS_OWNERDRAW : BS_FLAT)|
                    (above ? WS_CLIPSIBLINGS : 0),
                    0,0,0,0,owner_,reinterpret_cast<HMENU>(firstMarker+used),GetModuleHandleW(nullptr),nullptr);
                if (!button) break;
                markers_.push_back({button});
            }
            auto& m = markers_[used++];
            m.index = index;
            m.question = a.question;
            const auto label = (a.question ? L"Question " : L"Ribbon ") + fromUtf8(a.label);
            nameControl(m.button,label.c_str());
            SetWindowTextW(m.button,a.question ? L"?" : L"R");
            SendMessageW(m.button,WM_SETFONT,reinterpret_cast<WPARAM>(font),FALSE);
            SetWindowPos(m.button,above ? above : HWND_TOP,bounds.left-side-gap,bounds.top+pt.y,side,side,SWP_SHOWWINDOW|SWP_NOACTIVATE);
            if (chips) InvalidateRect(m.button,nullptr,FALSE);
        }
    }
    for (; used < markers_.size(); ++used) {
        markers_[used].index = -1;
        ShowWindow(markers_[used].button,SW_HIDE);
    }
}

int Panels::marker(UINT id) const {
    if (id < firstMarker || id-firstMarker >= markers_.size()) return -1;
    return markers_[id-firstMarker].index;
}

bool Panels::markerQuestion(UINT id) const {
    return id >= firstMarker && id-firstMarker < markers_.size() && markers_[id-firstMarker].question;
}

void Panels::indicate(const EditorDocument& doc) {
    if (!owner_) return;
    const auto count = doc.annotations().size();
    const auto name = count ? L"Study (" + std::to_wstring(count) + L")" : L"Study";
    SetWindowTextW(GetDlgItem(owner_,studyPanel),name.c_str());
    if (studying && navigation) study(doc,showingOutline);
}

void Panels::study(const EditorDocument& doc, bool headings) {
    showingOutline = headings;
    studying = true;
    const auto list = item(marksList);
    const int old = static_cast<int>(SendMessageW(list,LB_GETCURSEL,0,0));
    SendMessageW(list,LB_RESETCONTENT,0,0);
    marks_.clear();
    auto add = [&](int value, const std::wstring& label) {
        marks_.push_back(value);
        SendMessageW(list,LB_ADDSTRING,0,reinterpret_cast<LPARAM>(label.c_str()));
    };
    if (headings) {
        for (std::size_t i = 0; i < doc.styles().size(); ++i) {
            const auto role = doc.styles()[i].role;
            if (role < Role::title || role > Role::heading3) continue;
            add(doc.start(i),L"H" + std::to_wstring(static_cast<int>(role)) + L"  " + paragraph(doc,doc.start(i),128));
        }
    } else {
        int i{};
        for (const auto& a : doc.annotations()) {
            std::wstring label = a.at < 0 ? L"Needs placement • " : L"";
            label += a.question ? L"Q • " : L"Ribbon • ";
            label += fromUtf8(a.label);
            if (a.at < 0) label += L"  " + wide(a.context);
            else if (a.label.empty()) label += paragraph(doc,a.at,80);
            add(i++,label);
        }
    }
    const auto name = std::wstring(headings ? L"Outline" : L"Study") + L"  •  " + std::to_wstring(marks_.size());
    SetWindowTextW(item(studyInfo),name.c_str());
    if (!marks_.empty()) SendMessageW(list,LB_SETCURSEL,std::clamp(old,0,static_cast<int>(marks_.size())-1),0);
}

int Panels::mark() const {
    const auto i = static_cast<std::size_t>(SendMessageW(item(marksList),LB_GETCURSEL,0,0));
    return i < marks_.size() ? marks_[i] : -1;
}
}
