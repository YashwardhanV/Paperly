#include "book.h"
#include <windows.h>
#include <algorithm>
#include <charconv>

namespace paperly::publishing {
fs::path resources() {
    std::wstring buffer(32768,0);
    const auto n=GetModuleFileNameW(nullptr,buffer.data(),static_cast<DWORD>(buffer.size()));
    require(n && n<buffer.size());
    buffer.resize(n);
    return fs::path(buffer).parent_path();
}

Book::Book():db_(openJob(".")) {
    Statement q(db_.get(),"SELECT * FROM options WHERE version=1");
    require(q.next());
    auto& s=settings;
    int i=0;
    for (auto field : {&s.format,&s.questions,&s.lf,&s.letter,&s.dark,&s.ruled,&s.handwriting,&s.notebook}) {
        auto n=q.number(++i);
        require(n>=0 && n<=(i<=2?2:1));
        *field=static_cast<int>(n);
    }
    s.title=q.string(9); s.author=q.string(10); s.locale=q.string(11); s.id=q.string(12);
    require(s.format==FORMAT_ID && !s.title.empty() && s.title.size()<=1024 && s.author.size()<=1024 &&
            s.locale.size()<=96 && s.id.size()==36);
    Statement c(db_.get(),"SELECT seq,id,title FROM chapters ORDER BY seq");
    while(c.next()) {
        require(chapters.size()<50000 && c.number(0)==static_cast<int>(chapters.size()+1) && c.string(2).size()<=4096);
        chapters.push_back({static_cast<int>(c.number(0)),c.number(1),c.string(2)});
    }
    require(!chapters.empty());
}

void Book::check(int chapter) {
    const auto now=GetTickCount64();
    if(now-lastCheck_<250) return;
    lastCheck_=now;
    require(!fs::exists("cancel"));
    std::uintmax_t total{};
    for(const auto& f:fs::directory_iterator(".")) if(f.is_regular_file()) total+=f.file_size();
    require(total<=quota);
    if(chapter) std::ofstream("progress")<<chapter;
}

void Book::chapterBlocks(const Chapter& chapter,const std::string& title,const std::function<void(const Block&)>& emit) {
    bool first=true;
    blocks(chapter.number,[&](const Block& b){
        if(first) {
            first=false;
            if(isHeadingText(b.style.role,b.text,title)) {
                auto heading=b;
                heading.style.role=Role::title;
                emit(heading);
                return;
            }
            emit({0,{Role::title},title.empty()?"Untitled":title,{}});
        }
        emit(b);
    });
    require(!first);
}

void Book::blocks(int chapter,const std::function<void(const Block&)>& emit) {
    Statement b(db_.get(),"SELECT seq,role,alignment,depth,body FROM paragraphs WHERE chapter=? ORDER BY seq");
    Statement spans(db_.get(),"SELECT seq,start,stop,kind,target,name FROM runs WHERE chapter=? ORDER BY seq,start");
    Statement marks(db_.get(),"SELECT seq,label FROM questions WHERE chapter=? AND seq>0 ORDER BY seq,rowid");
    for(auto stmt:{&b,&spans,&marks}) stmt->bind(1,chapter);
    bool span=spans.next(), mark=settings.questions && marks.next();
    int count=0;
    auto question=[&]{
        Block q{++count,{Role::quote},marks.string(1),{},true};
        require(q.text.size()<=2048);
        emit(q);
        mark=marks.next();
    };
    while(b.next()) {
        check(chapter);
        require(b.number(0)>0 && b.number(0)<=50000 && b.number(1)>=0 && b.number(1)<=lastRoleCode &&
                b.number(2)>=0 && b.number(2)<=3 && b.number(3)>=0 && b.number(3)<=6);
        Block bl{static_cast<int>(b.number(0)),styleFrom(static_cast<int>(b.number(1)),static_cast<Alignment>(b.number(2)),
                 static_cast<int>(b.number(3))),b.string(4),{}};
        while(span && spans.number(0)==bl.number) {
            require(spans.number(1)>=0 && spans.number(2)>spans.number(1) &&
                    spans.number(2)<=static_cast<int64_t>(bl.text.size()) && spans.number(3)>=0 && spans.number(3)<=3 &&
                    spans.number(4)>=0 && spans.number(4)<=static_cast<int64_t>(chapters.size()) && spans.string(5).size()<=4096);
            bl.spans.push_back({static_cast<int>(spans.number(1)),static_cast<int>(spans.number(2)),
                                static_cast<SpanKind>(spans.number(3)),spans.string(5)});
            bl.chapters.push_back(static_cast<int>(spans.number(4)));
            span=spans.next();
        }
        emit(bl);
        while(mark && settings.questions==1 && marks.number(0)==bl.number) question();
    }
    while(mark) question();
}
}

int main(int argc,char** argv) {
    using namespace paperly::publishing;
    SetErrorMode(SEM_FAILCRITICALERRORS|SEM_NOGPFAULTERRORBOX);
    SetDefaultDllDirectories(LOAD_LIBRARY_SEARCH_APPLICATION_DIR|LOAD_LIBRARY_SEARCH_SYSTEM32);
    try {
        Book book;
#if FORMAT_ID == 1
        if(argc==2) {
            int page{};
            require(std::from_chars(argv[1],argv[1]+strlen(argv[1]),page).ec==std::errc{} && page>=0);
            preview(page);
            return 0;
        }
#else
        (void)argv;
#endif
        require(argc==1 && !fs::exists("result"));
        render(book);
        require(fs::is_regular_file("result") && fs::file_size("result")+fs::file_size("job.db")<=quota);
        return 0;
    } catch(...) { return 1; }
}
