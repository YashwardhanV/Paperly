#include "export.h"
#include "surface.h"
#include "platform.h"
#include "text.h"
#include <commdlg.h>
#include <richedit.h>
#include <shellapi.h>
#include <sddl.h>
#include <algorithm>
#include <array>
#include <chrono>
#include <utility>

namespace paperly::publishing {
namespace {
constexpr const wchar_t* formats[]={L"txt",L"pdf",L"epub"};
constexpr int scope=401,format=402,notes=403,up=404,down=405,title=406,author=407,questions=408,
    paper=409,dark=410,ruled=411,hand=412,remember=413,warning=414,policy=415,detached=416;
constexpr int status=421,canvas=422,content=423,prev=424,next=425,narrow=426,large=427,openFile=428,folder=429;

int combo(HWND d,int id) {return static_cast<int>(SendDlgItemMessageW(d,id,CB_GETCURSEL,0,0));}
void fill(HWND d,int id,std::initializer_list<const wchar_t*> values,int selected) {
    SendDlgItemMessageW(d,id,CB_RESETCONTENT,0,0);
    for(auto v:values) SendDlgItemMessageW(d,id,CB_ADDSTRING,0,reinterpret_cast<LPARAM>(v));
    SendDlgItemMessageW(d,id,CB_SETCURSEL,selected,0);
}
std::string field(HWND d,int id) {
    wchar_t value[257]{};
    GetDlgItemTextW(d,id,value,257);
    return toUtf8(value);
}

struct Setup {
    Selection list;
    fs::path ini;
    Options result{};
    std::wstring missing;
    bool selected(HWND d,int i) const {
        const int mode=combo(d,scope);
        if(!mode) return list.entries.at(i).id==list.active;
        return mode==1 || SendDlgItemMessageW(d,notes,LB_GETSEL,i,0)>0;
    }
    void update(HWND d,bool reset) {
        auto mode=combo(d,scope);
        if(reset) {
            SendDlgItemMessageW(d,notes,LB_RESETCONTENT,0,0);
            SetDlgItemTextW(d,title,fromUtf8(list.name).c_str());
        }
        missing.clear();
        int count=0;
        for(int i=0;i<static_cast<int>(list.entries.size());++i) {
            const auto& entry=list.entries[i];
            if(reset) {
                auto name=fromUtf8(entry.name);
                SendDlgItemMessageW(d,notes,LB_ADDSTRING,0,reinterpret_cast<LPARAM>(name.c_str()));
                if(mode==1 || entry.id==list.active) SendDlgItemMessageW(d,notes,LB_SETSEL,TRUE,i);
                if(!mode && entry.id==list.active) SetDlgItemTextW(d,title,name.c_str());
            }
            if(selected(d,i)) {
                ++count;
                for(const auto& q:entry.detached) missing+=fromUtf8(entry.name+" — "+q)+L"\r\n";
            }
        }
        EnableWindow(GetDlgItem(d,notes),mode!=0);
        EnableWindow(GetDlgItem(d,up),mode!=0);
        EnableWindow(GetDlgItem(d,down),mode!=0);
        EnableWindow(GetDlgItem(d,IDOK),count>0);
        EnableWindow(GetDlgItem(d,detached),!missing.empty());
        SetDlgItemTextW(d,warning,(std::to_wstring(count)+L" selected."+
            (missing.empty()?L"":L" Detached questions will be omitted. Cancel to reattach them.")).c_str());
    }
    int pref(const wchar_t* key,int maximum=1) {
        return std::clamp(static_cast<int>(GetPrivateProfileIntW(L"Export",key,0,ini.c_str())),0,maximum);
    }
    void controls(HWND d) {
        const int f=combo(d,format);
        if(f==1) fill(d,paper,{L"A4",L"US Letter"},pref(L"Letter"));
        else if(f==0) fill(d,paper,{L"Windows (CRLF)",L"Portable (LF)"},pref(L"LF"));
        else fill(d,paper,{L"Reflowable"},0);
        EnableWindow(GetDlgItem(d,paper),f!=2);
        for(int id:{dark,ruled}) EnableWindow(GetDlgItem(d,id),f==1);
        for(int id:{hand,author,title}) EnableWindow(GetDlgItem(d,id),f!=0);
        SetDlgItemTextW(d,policy,f==1?L"PDF replaces writing fonts with Noto or Kalam and uses Noto Mono for code.":
            f==2?L"Readers can override fonts and page layout.":L"UTF-8 without BOM. Notebook titles precede each body.");
    }
    void accept(HWND d) {
        auto& o=result;
        o.format=combo(d,format); o.questions=combo(d,questions); o.notebook=combo(d,scope)!=0;
        o.lf=!o.format && combo(d,paper); o.letter=o.format==1 && combo(d,paper);
        o.dark=IsDlgButtonChecked(d,dark); o.ruled=IsDlgButtonChecked(d,ruled);
        o.handwriting=IsDlgButtonChecked(d,hand);
        o.title=field(d,title); o.author=field(d,author);
        if(o.title.empty()) o.title="Paperly";
        wchar_t locale[LOCALE_NAME_MAX_LENGTH]{};
        o.locale=GetUserDefaultLocaleName(locale,LOCALE_NAME_MAX_LENGTH)?toUtf8(locale):"en";
        o.id=newToken().substr(1,36);
        for(int i=0;i<static_cast<int>(list.entries.size());++i)
            if(selected(d,i)) o.order.push_back(list.entries[i].id);
        require(!o.order.empty());
        if(IsDlgButtonChecked(d,remember)) {
            auto set=[&](const wchar_t* k,int v){WritePrivateProfileStringW(L"Export",k,std::to_wstring(v).c_str(),ini.c_str());};
            set(L"Format",o.format); set(L"Questions",o.questions);
            set(L"Dark",o.dark); set(L"Ruled",o.ruled); set(L"Hand",o.handwriting);
            if(o.format==1) set(L"Letter",o.letter);
            if(!o.format) set(L"LF",o.lf);
        }
    }
};

INT_PTR CALLBACK settings(HWND d,UINT msg,WPARAM wp,LPARAM lp) try {
    if(msg==WM_INITDIALOG) SetWindowLongPtrW(d,DWLP_USER,lp);
    auto ptr=reinterpret_cast<Setup*>(GetWindowLongPtrW(d,DWLP_USER));
    if(!ptr) return FALSE;
    auto& ui=*ptr;
    if(msg==WM_INITDIALOG) {
        fill(d,scope,{L"Current note",L"Entire notebook",L"Selected notes"},ui.list.active?0:1);
        fill(d,format,{L"Plain text (.txt)",L"PDF (.pdf)",L"EPUB (.epub)"},ui.pref(L"Format",2));
        fill(d,questions,{L"Omit",L"After each paragraph",L"At chapter end"},ui.pref(L"Questions",2));
        for(int id:{title,author}) SendDlgItemMessageW(d,id,EM_SETLIMITTEXT,256,0);
        CheckDlgButton(d,dark,ui.pref(L"Dark"));
        CheckDlgButton(d,ruled,ui.pref(L"Ruled"));
        CheckDlgButton(d,hand,ui.pref(L"Hand"));
        ui.controls(d); ui.update(d,true);
        return TRUE;
    }
    if(msg!=WM_COMMAND) return FALSE;
    int id=LOWORD(wp);
    if(id==IDCANCEL) EndDialog(d,IDCANCEL);
    else if(id==IDOK) {ui.accept(d); EndDialog(d,IDOK);}
    else if(id==detached) MessageBoxW(d,ui.missing.c_str(),L"Detached questions omitted",MB_OK);
    else if(id==scope && HIWORD(wp)==CBN_SELCHANGE) ui.update(d,true);
    else if(id==format && HIWORD(wp)==CBN_SELCHANGE) ui.controls(d);
    else if(id==notes && HIWORD(wp)==LBN_SELCHANGE) ui.update(d,false);
    else if(id==up || id==down) {
        auto box=GetDlgItem(d,notes);
        int i=static_cast<int>(SendMessageW(box,LB_GETCARETINDEX,0,0));
        int j=i+(id==up?-1:1);
        if(i>=0 && j>=0 && j<static_cast<int>(ui.list.entries.size())) {
            auto selected=SendMessageW(box,LB_GETSEL,i,0);
            auto& entries=ui.list.entries;
            std::swap(entries[i],entries[j]);
            auto text=fromUtf8(entries[j].name);
            SendMessageW(box,LB_DELETESTRING,i,0);
            SendMessageW(box,LB_INSERTSTRING,j,reinterpret_cast<LPARAM>(text.c_str()));
            SendMessageW(box,LB_SETSEL,selected,j);
            SendMessageW(box,LB_SETCARETINDEX,j,FALSE);
            ui.update(d,false);
        }
    } else return FALSE;
    return TRUE;
} catch(...) { EndDialog(d,-1); return TRUE; }

void createPrivate(const fs::path& path) {
    PSECURITY_DESCRIPTOR sd{};
    require(ConvertStringSecurityDescriptorToSecurityDescriptorW(L"D:P(A;OICI;FA;;;OW)",SDDL_REVISION_1,&sd,nullptr)!=0);
    SECURITY_ATTRIBUTES attr{sizeof(attr),sd,FALSE};
    auto ok=CreateDirectoryW(path.c_str(),&attr);
    LocalFree(sd);
    require(ok!=FALSE);
}

}

void runHelper(const fs::path& root,int fmt,int page,std::atomic_bool& cancel) {
    std::wstring exe(32768,0);
    exe.resize(GetModuleFileNameW(nullptr,exe.data(),static_cast<DWORD>(exe.size())));
    const auto path=fs::path(exe).parent_path()/"export"/(std::wstring(formats[fmt])+L".exe");
    auto command=L"\""+path.wstring()+L"\"";
    if(page>=0) command+=L" "+std::to_wstring(page);
    Handle group(CreateJobObjectW(nullptr,nullptr));
    JOBOBJECT_EXTENDED_LIMIT_INFORMATION limit{};
    limit.BasicLimitInformation.LimitFlags=JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
    require(SetInformationJobObject(group.get(),JobObjectExtendedLimitInformation,&limit,sizeof(limit))!=FALSE);
    STARTUPINFOW info{}; info.cb=sizeof(info);
    PROCESS_INFORMATION pi{};
    require(CreateProcessW(path.c_str(),command.data(),nullptr,nullptr,FALSE,CREATE_NO_WINDOW|CREATE_SUSPENDED,
                           nullptr,root.c_str(),&info,&pi)!=FALSE);
    Handle process(pi.hProcess),thread(pi.hThread);
    if(!AssignProcessToJobObject(group.get(),pi.hProcess) || ResumeThread(pi.hThread)==DWORD(-1)) {
        TerminateProcess(pi.hProcess,1);
        throw std::runtime_error("Could not start export");
    }
    int ticks=0;
    while(WaitForSingleObject(pi.hProcess,50)==WAIT_TIMEOUT) {
        if(cancel) {
            if(++ticks==1) std::ofstream(root/"cancel").put('1');
            if(ticks==20) TerminateJobObject(group.get(),1);
        }
    }
    DWORD code{};
    require(GetExitCodeProcess(pi.hProcess,&code) && !code);
}

const wchar_t* formatExtension(int format) { return formats[std::clamp(format,0,2)]; }

fs::path createJob(const fs::path& profile,const std::string& id) {
    const auto base=profile/L"exports";
    fs::create_directories(base);
    require(!(GetFileAttributesW(base.c_str())&FILE_ATTRIBUTE_REPARSE_POINT));
    const auto job=base/("job-"+id);
    createPrivate(job);
    std::ofstream(job/"paperly.job").put('1');
    return job;
}

void retune(const fs::path& root,const Options& o) {
    {
        auto db=sql::open(path8(root/"job.db"),SQLITE_OPEN_READWRITE);
        Statement update(db.get(),"UPDATE options SET format=?,questions=?,lf=?,letter=?,dark=?,ruled=?,handwriting=?,"
                                  "notebook=?,title=?,author=?,locale=?");
        int i=0;
        for(auto v:{o.format,o.questions,o.lf,o.letter,o.dark,o.ruled,o.handwriting,o.notebook}) update.bind(++i,v);
        for(const auto* v:{&o.title,&o.author,&o.locale}) update.bind(++i,*v);
        update.next();
    }
    for(const auto* name:{L"result",L"page",L"progress",L"warning",L"cancel"}) {
        std::error_code ec;
        fs::remove(root/name,ec);
    }
}

PagePixels readPage(const fs::path& root) {
    PagePixels page;
    std::ifstream file(root/"page",std::ios::binary);
    file.read(reinterpret_cast<char*>(&page.count),4);
    file.read(reinterpret_cast<char*>(&page.height),4);
    require(page.count>0 && page.height>0 && page.height<1900);
    page.pixels.resize(1050*static_cast<std::size_t>(page.height)*4);
    file.read(reinterpret_cast<char*>(page.pixels.data()),static_cast<std::streamsize>(page.pixels.size()));
    require(file.good());
    std::ifstream(root/"warning")>>page.warningChapter>>page.warningBlock;
    return page;
}

void drawPage(HDC dc,const RECT& r,const PagePixels& page,COLORREF background) {
    SetDCBrushColor(dc,background);
    FillRect(dc,&r,static_cast<HBRUSH>(GetStockObject(DC_BRUSH)));
    if(page.pixels.empty()) return;
    BITMAPINFO info{};
    auto& h=info.bmiHeader;
    h.biSize=sizeof(h); h.biWidth=1050; h.biHeight=-page.height; h.biPlanes=1; h.biBitCount=32;
    auto scale=std::min((r.right-r.left-10)/1050.0,(r.bottom-r.top-10)/double(page.height));
    const int w=static_cast<int>(1050*scale),v=static_cast<int>(page.height*scale);
    SetStretchBltMode(dc,HALFTONE);
    SetBrushOrgEx(dc,0,0,nullptr);
    StretchDIBits(dc,r.left+(r.right-r.left-w)/2,r.top+(r.bottom-r.top-v)/2,w,v,0,0,1050,page.height,
                  page.pixels.data(),&info,DIB_RGB_COLORS,SRCCOPY);
}

Export::~Export() {
    cancel_=true;
    if(worker_.joinable()) worker_.join();
    if(!root_.empty()) {std::error_code ec; fs::remove_all(root_,ec);}
}

void Export::cleanup(const fs::path& profile) try {
    auto dir=profile/L"exports";
    if(!fs::exists(dir) || GetFileAttributesW(dir.c_str())&FILE_ATTRIBUTE_REPARSE_POINT) return;
    for(const auto& job:fs::directory_iterator(dir)) {
        auto name=job.path().filename().wstring();
        if(name.size()==40 && name.starts_with(L"job-") &&
           name.find_first_not_of(L"0123456789abcdefABCDEF-",4)==std::wstring::npos &&
           !(GetFileAttributesW(job.path().c_str())&FILE_ATTRIBUTE_REPARSE_POINT) &&
           fs::is_regular_file(job.path()/"paperly.job")) {
            std::error_code ec;
            fs::remove_all(job.path(),ec);
        }
    }
} catch(...) {}

void Export::open(HWND owner,const fs::path& profile,const Note& note) try {
    if(dialog_) {ShowWindow(dialog_,SW_RESTORE); SetForegroundWindow(dialog_); return;}
    profile_=profile;
    Setup setup{list(profile,note.notebook,note.id),profile/L"export.ini",{},{}};
    if(setup.list.entries.empty()) {
        MessageBoxW(owner,L"Write a note before exporting this notebook.",L"Paperly",MB_OK);
        return;
    }
    auto result=DialogBoxParamW(GetModuleHandleW(nullptr),MAKEINTRESOURCEW(400),owner,settings,
                                reinterpret_cast<LPARAM>(&setup));
    if(result==IDCANCEL) return;
    require(result==IDOK);
    options_=std::move(setup.result);
    root_=createJob(profile,options_.id);
    page_=height_=done_=0;
    count_=static_cast<int>(options_.order.size());
    cancel_=saved_=replace_=false;
    dialog_=CreateDialogParamW(GetModuleHandleW(nullptr),MAKEINTRESOURCEW(420),owner,procedure,reinterpret_cast<LPARAM>(this));
    require(dialog_!=nullptr);
    enable(false);
    ShowWindow(dialog_,SW_SHOW);
    start(-1);
} catch(...) {
    close();
    MessageBoxW(owner,L"Could not prepare the export. Check the library and available space.",L"Paperly",MB_ICONERROR);
}

void Export::start(int page) {
    // Pin on the save barrier before returning control to the editor. Transfer exclusive
    // ownership of this read-only connection to the snapshot thread.
    auto reader=page<0?pin(profile_):sql::Connection(nullptr,sqlite3_close);
    state_=page<0?copying:previewing;
    std::vector<unsigned char>().swap(pixels_);
    enable(false);
    SetDlgItemTextW(dialog_,status,page<0?L"Copying saved notes…":L"Rendering PDF page…");
    SetTimer(dialog_,1,250,nullptr);
    worker_=std::thread([this,page,reader=std::move(reader)]() mutable {
        try {
            if(reader) {
                snapshot(reader.get(),root_,options_,cancel_,done_);
                reader.reset();
                state_=rendering;
            }
            require(!cancel_);
            runHelper(root_,options_.format,page,cancel_);
            state_=generated;
        } catch(...) {state_=failed;}
    });
}

void Export::enable(bool ready) {
    auto show=[&](int id,bool visible){ShowWindow(GetDlgItem(dialog_,id),visible?SW_SHOW:SW_HIDE);};
    for(int id:{openFile,folder}) show(id,saved_);
    for(int id:{narrow,large}) show(id,options_.format==2 && ready);
    for(int id:{prev,next}) show(id,options_.format!=0 && ready);
    EnableWindow(GetDlgItem(dialog_,prev),page_>0);
    EnableWindow(GetDlgItem(dialog_,next),page_+1<count_);
    EnableWindow(GetDlgItem(dialog_,IDOK),ready);
    show(canvas,options_.format==1 || !ready);
    show(content,options_.format!=1 && ready);
    SetDlgItemTextW(dialog_,IDCANCEL,saved_?L"Close":L"Cancel");
}

void Export::tick() {
    auto state=state_.load();
    if(state==copying || state==rendering) {
        int n=done_;
        if(state==rendering) {n=0; std::ifstream(root_/"progress")>>n;}
        auto message=(state==copying?L"Copying saved notes   ":L"Creating export   ")+
            std::to_wstring(n)+L" / "+std::to_wstring(options_.order.size());
        SetDlgItemTextW(dialog_,status,cancel_?L"Canceling…":message.c_str());
        return;
    }
    if(state==previewing || state==writing || state==idle) return;
    KillTimer(dialog_,1);
    worker_.join();
    state_=idle;
    if(cancel_) {close(); return;}
    if(state==failed) {
        MessageBoxW(dialog_,L"Export stopped before saving. Check available space and the export files, or retry with fewer notes.",
                    L"Paperly export failed",MB_ICONERROR);
        close();
    } else if(state==locked) {
        enable(true);
        auto action=MessageBoxW(dialog_,L"Could not replace the file. Close it or free disk space, then retry. "
                               L"Choose Cancel to return to Save As.",L"Export still available",MB_RETRYCANCEL|MB_ICONWARNING);
        if(action==IDRETRY) save();
    } else if(state==published) {
        saved_=true;
        enable(true);
        SetDlgItemTextW(dialog_,status,(L"Saved to "+target_.wstring()).c_str());
    } else display();
}

std::wstring showText(HWND view,const fs::path& root,const Options& options,int chapter,bool large,bool narrow,
                      int& chapters) {
    std::wstring msg;
    chapters=static_cast<int>(options.order.size());
    std::wstring text;
    std::vector<BlockStyle> styles;
    std::vector<InlineSpan> spans;
    if(!options.format) {
        std::ifstream file(root/"result",std::ios::binary);
        std::string bytes(65540,0);
        file.read(bytes.data(),static_cast<std::streamsize>(bytes.size()));
        auto size=static_cast<std::size_t>(file.gcount());
        if(size>65536) {
            size=65536;
            while((bytes[size]&192)==128) --size;
        }
        text=logicalLines(fromUtf8(std::string_view(bytes).substr(0,size)));
        msg=options.lf?L"UTF-8   ·   LF":L"UTF-8   ·   CRLF";
        if(fs::file_size(root/"result")>size) msg+=L"   ·   First 64 KiB shown";
    } else {
        msg=L"Approximate EPUB layout   ·   Chapter "+std::to_wstring(chapter+1)+L" of "+std::to_wstring(chapters);
        auto db=openJob(root);
        Statement name(db.get(),"SELECT title FROM chapters WHERE seq=?");
        name.bind(1,chapter+1);
        require(name.next());
        const auto chapterTitle=name.string(0);
        Statement rows(db.get(),"SELECT seq,role,alignment,depth,body FROM paragraphs WHERE chapter=? ORDER BY seq");
        rows.bind(1,chapter+1);
        Statement runs(db.get(),"SELECT start,stop,kind FROM runs WHERE chapter=? AND seq=?");
        Statement marks(db.get(),"SELECT seq,label FROM questions WHERE chapter=? AND seq>0 ORDER BY seq,rowid");
        marks.bind(1,chapter+1);
        bool mark=options.questions && marks.next();
        auto question=[&]{
            text+=L"\nQuestion · "+fromUtf8(marks.string(1));
            styles.push_back({Role::quote});
            mark=marks.next();
        };
        bool clipped=false;
        while(rows.next()) {
            auto str=rows.string(4);
            if(text.size()>32000 || styles.size()>=400) {clipped=true; break;}
            auto style=styleFrom(static_cast<int>(rows.number(1)),static_cast<Alignment>(rows.number(2)),
                                 static_cast<int>(rows.number(3)));
            if(styles.empty()) {
                if(isHeadingText(style.role,str,chapterTitle)) style.role=Role::title;
                else {
                    text=chapterTitle.empty()?L"Untitled":fromUtf8(chapterTitle);
                    styles.push_back({Role::title});
                }
            }
            if(!styles.empty()) text+=L'\n';
            // The preview shows the box as the EPUB does, so its text is not struck through.
            if(style.role==Role::task) text+=std::exchange(style.done,false)?L"\u2611 ":L"\u2610 ";
            const int offset=static_cast<int>(text.size());
            auto body=fromUtf8(str);
            if(body.size()>32000) {
                body.resize(32000);
                if(IS_HIGH_SURROGATE(body.back())) body.pop_back();
                clipped=true;
            }
            text+=body;
            styles.push_back(style);
            runs.bind(1,chapter+1); runs.bind(2,rows.number(0));
            while(!clipped && runs.next()) {
                auto at=[&](int col){return offset+static_cast<int>(fromUtf8(std::string_view(str).substr(0,runs.number(col))).size());};
                spans.push_back({at(0),at(1),static_cast<SpanKind>(runs.number(2)),{}});
            }
            runs.reset();
            while(mark && options.questions==1 && marks.number(0)==rows.number(0)) question();
            if(clipped) break;
        }
        while(mark && !clipped && text.size()<32000) question();
        if(clipped || mark) msg+=L"   ·   Excerpt";
    }
    SendMessageW(view,WM_SETREDRAW,FALSE,0);
    EditorDocument doc;
    doc.reset({text.begin(),text.end()},{},std::move(spans),std::move(styles));
    Surface surface;
    Appearance look;
    look.ruled=look.cursive=false;
    look.face=!options.format?Face::mono:options.handwriting?Face::handwriting:Face::reading;
    surface.resolve(look,false,false);
    surface.zoom=large?150:100;
    surface.prepare(view);
    SetWindowTextW(view,editorLines(text).c_str());
    surface.project(view,doc,0,SIZE_MAX,true);
    RECT bounds{};
    GetClientRect(view,&bounds);
    int margin=narrow?bounds.right/5:9;
    InflateRect(&bounds,-margin,-7);
    SendMessageW(view,EM_SETRECT,0,reinterpret_cast<LPARAM>(&bounds));
    SendMessageW(view,EM_SETSEL,0,0);
    SendMessageW(view,WM_SETREDRAW,TRUE,0);
    InvalidateRect(view,nullptr,TRUE);
    return msg;
}

void Export::display() {
    std::wstring msg;
    if(options_.format==1) {
        auto page=readPage(root_);
        require(page.count>page_);
        count_=page.count;
        height_=page.height;
        pixels_=std::move(page.pixels);
        InvalidateRect(GetDlgItem(dialog_,canvas),nullptr,FALSE);
        msg=L"PDF preview   ·   Page "+std::to_wstring(page_+1)+L" of "+std::to_wstring(count_);
        if(page.warningChapter || page.warningBlock)
            msg+=L"   ·   Missing glyphs in chapter "+std::to_wstring(page.warningChapter)+L", paragraph "+
                 std::to_wstring(page.warningBlock)+L". Try another font or export as EPUB.";
    } else {
        msg=showText(GetDlgItem(dialog_,content),root_,options_,page_,IsDlgButtonChecked(dialog_,large),
                     IsDlgButtonChecked(dialog_,narrow),count_);
    }
    SetDlgItemTextW(dialog_,status,msg.c_str());
    enable(true);
}

void Export::draw(const DRAWITEMSTRUCT& item) {
    PagePixels page;
    page.height=height_;
    page.pixels.swap(pixels_);
    drawPage(item.hDC,item.rcItem,page,GetSysColor(COLOR_APPWORKSPACE));
    pixels_.swap(page.pixels);
}

void Export::save() {
    saved_=false;
    enable(false);
    SetDlgItemTextW(dialog_,status,L"Saving export…");
    state_=writing;
    SetTimer(dialog_,1,250,nullptr);
    worker_=std::thread([this]{
        try {state_=publish(root_/"result",target_,replace_,cancel_)?published:locked;}
        catch(...) {state_=locked;}
    });
}

void Export::choose() {
    std::array<wchar_t,32768> file{};
    const auto name=std::wstring(L"Paperly.")+formats[options_.format];
    std::ranges::copy(name,file.begin());
    constexpr const wchar_t* filters[]={L"UTF-8 text\0*.txt\0",L"PDF document\0*.pdf\0",L"EPUB book\0*.epub\0"};
    OPENFILENAMEW picker{};
    picker.lStructSize=sizeof(picker);
    picker.hwndOwner=dialog_;
    picker.lpstrFilter=filters[options_.format];
    picker.lpstrDefExt=formats[options_.format];
    picker.lpstrFile=file.data();
    picker.nMaxFile=static_cast<DWORD>(file.size());
    picker.Flags=OFN_PATHMUSTEXIST|OFN_NOCHANGEDIR|OFN_EXPLORER;
    if(!GetSaveFileNameW(&picker)) return;
    const fs::path path=file.data();
    if(_wcsicmp(path.extension().c_str(),name.substr(7).c_str())!=0 ||
       path.filename().wstring().find(L':')!=std::wstring::npos ||
       fs::equivalent(path.parent_path(),root_)) {
        MessageBoxW(dialog_,L"Choose a filename with the selected format extension outside the staging folder.",
                    L"Paperly export",MB_ICONWARNING);
        return;
    }
    replace_=fs::exists(path);
    if(replace_ && MessageBoxW(dialog_,(L"Replace the existing file?\n"+path.wstring()).c_str(),
                L"Confirm replacement",MB_YESNO|MB_ICONWARNING|MB_DEFBUTTON2)!=IDYES) return;
    target_=path;
    save();
}

void Export::close() {
    cancel_=true;
    if(worker_.joinable()) worker_.join();
    if(dialog_) DestroyWindow(dialog_);
    dialog_=nullptr;
    state_=idle;
    std::vector<unsigned char>().swap(pixels_);
    if(!root_.empty()) {
        std::error_code ec;
        fs::remove_all(root_,ec);
        root_.clear();
    }
}

bool Export::closing(HWND owner) {
    if(!active()) return true;
    if((!saved_ || worker_.joinable()) && MessageBoxW(owner,L"Cancel this export and quit? Choose No to finish exporting first.",
        L"Export in progress",MB_YESNO|MB_DEFBUTTON2|MB_ICONQUESTION)!=IDYES) {
        ShowWindow(dialog_,SW_RESTORE);
        SetForegroundWindow(dialog_);
        return false;
    }
    close();
    return true;
}
bool Export::keyboard(MSG& msg) {
    if(!dialog_ || (msg.hwnd!=dialog_ && !IsChild(dialog_,msg.hwnd))) return false;
    if(!IsDialogMessageW(dialog_,&msg)) {
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }
    return true;
}

INT_PTR CALLBACK Export::procedure(HWND d,UINT msg,WPARAM wp,LPARAM lp) {
    if(msg==WM_INITDIALOG) {
        SetWindowLongPtrW(d,DWLP_USER,lp);
        nameControl(GetDlgItem(d,content),L"Export preview");
        return TRUE;
    }
    auto self=reinterpret_cast<Export*>(GetWindowLongPtrW(d,DWLP_USER));
    if(!self) return FALSE;
    try {
        if(msg==WM_TIMER) self->tick();
        else if(msg==WM_DRAWITEM) self->draw(*reinterpret_cast<DRAWITEMSTRUCT*>(lp));
        else if(msg==WM_CLOSE || (msg==WM_COMMAND && LOWORD(wp)==IDCANCEL)) {
            if(self->worker_.joinable()) self->cancel_=true;
            else self->close();
        } else if(msg==WM_COMMAND && self->state_==idle && !HIWORD(wp)) {
            switch(LOWORD(wp)) {
            case IDOK: self->choose(); break;
            case prev: case next: {
                int page=self->page_+(LOWORD(wp)==prev?-1:1);
                if(page<0 || page>=self->count_) break;
                self->page_=page;
                if(self->options_.format==1) self->start(page);
                else self->display();
                break;
            }
            case large: case narrow: self->display(); break;
            case openFile: case folder:
                if(self->saved_) {
                    const auto path=LOWORD(wp)==folder?self->target_.parent_path():self->target_;
                    ShellExecuteW(d,L"open",path.c_str(),nullptr,nullptr,SW_SHOW);
                }
                break;
            default: return FALSE;
            }
        } else return FALSE;
        return TRUE;
    } catch(...) {
        MessageBoxW(d,L"Unable to complete this export. Check the destination and try again.",L"Paperly",MB_ICONERROR);
        self->close();
        return TRUE;
    }
}
}
