#include "snapshot.h"
#include "library_file.h"
#include "note_store.h"
#include "platform.h"
#include "text.h"
#include <algorithm>
#include <chrono>
#include <map>

namespace paperly::publishing {
sql::Connection pin(const fs::path& profile) {
    auto db=sql::open(activeLibraryFile(path8(profile)),SQLITE_OPEN_READONLY);
    sql::execute(db.get(),"BEGIN; SELECT id FROM notebooks LIMIT 1");
    return db;
}
Selection list(const fs::path& profile,NoteId notebook,NoteId active) {
    auto db=pin(profile);
    Selection result{notebook,active,{},{}};
    Statement name(db.get(),"SELECT title FROM notebooks WHERE id=?");
    name.bind(1,notebook);
    require(name.next());
    result.name=name.string(0);
    Statement notes(db.get(),"SELECT id,coalesce(manual_title,derived_title) FROM notes "
                             "WHERE notebook_id=? AND deleted_utc IS NULL ORDER BY sort_key,id LIMIT 50001");
    notes.bind(1,notebook);
    Statement detached(db.get(),"SELECT label FROM anchors WHERE note_id=? AND question AND block_id IS NULL");
    while(notes.next()) {
        require(result.entries.size()<50000);
        Entry row{notes.number(0),notes.string(1),{}};
        detached.bind(1,row.id);
        while(detached.next()) row.detached.push_back(detached.string(0));
        detached.reset();
        result.entries.push_back(std::move(row));
    }
    return result;
}

void snapshot(sqlite3* reader,const fs::path& root,const Options& opt,std::atomic_bool& cancel,std::atomic_int& done) {
    using namespace std::chrono;
    const auto start=steady_clock::now();
    const auto wal=fs::path(fromUtf8(sqlite3_db_filename(reader,"main"))+L"-wal");
    auto size=[&]{return fs::exists(wal)?fs::file_size(wal):0;};
    const auto initial=size();
    auto db=sql::open(path8(root/"job.db"),SQLITE_OPEN_CREATE|SQLITE_OPEN_READWRITE);
    auto out=db.get();
    sql::execute(out,R"(
        PRAGMA journal_mode=OFF;
        PRAGMA page_size=4096;
        PRAGMA max_page_count=131072;
        CREATE TABLE options(version,format,questions,lf,letter,dark,ruled,handwriting,notebook,title,author,locale,id);
        CREATE TABLE chapters(seq INTEGER PRIMARY KEY,id UNIQUE,rev,title,appearance);
        CREATE TABLE paragraphs(chapter,seq,block,role,alignment,depth,body,PRIMARY KEY(chapter,seq)) WITHOUT ROWID;
        CREATE TABLE runs(chapter,seq,start,stop,kind,target,name);
        CREATE INDEX run_order ON runs(chapter,seq,start);
        CREATE TABLE questions(chapter,seq,offset,label);
        CREATE INDEX question_order ON questions(chapter,seq);
    )");
    sql::Transaction tx(out);
    Statement opts(out,"INSERT INTO options VALUES(1,?,?,?,?,?,?,?,?,?,?,?,?)");
    int i=0;
    for(auto v:{opt.format,opt.questions,opt.lf,opt.letter,opt.dark,opt.ruled,opt.handwriting,opt.notebook})
        opts.bind(++i,v);
    for(const auto* v:{&opt.title,&opt.author,&opt.locale,&opt.id}) opts.bind(++i,*v);
    opts.next();
    Statement chapter(out,"INSERT INTO chapters VALUES(?,?,?,?,?)");
    Statement paragraph(out,"INSERT INTO paragraphs VALUES(?,?,?,?,?,?,?)");
    // A link (kind 3) has its note's chapter, 0 outside this export, and the title the note has now.
    Statement run(out,"INSERT INTO runs VALUES(?,?,?,?,?,?,?)");
    Statement linked(reader,"SELECT coalesce(manual_title,derived_title) FROM notes WHERE id=?");
    std::map<std::string,int> chapterOf;
    for(const auto id:opt.order) chapterOf.emplace(std::to_string(id),static_cast<int>(chapterOf.size())+1);
    Statement question(out,"INSERT INTO questions VALUES(?,?,?,?)");
    Statement estimate(reader,"SELECT sum(length(cast(text_utf8 AS blob))),count(*) FROM blocks WHERE note_id=?");
    std::uint64_t bytes=0;
    for(auto id:opt.order) {
        require(!cancel);
        estimate.bind(1,id);
        require(estimate.next() && estimate.number(0)<=(4<<20) && estimate.number(1)<=50000);
        bytes+=estimate.number(0)+estimate.number(1)*24;
        require(bytes<=quota);
        estimate.reset();
    }
    require(fs::space(root).available>bytes);
    int index=0;
    for(auto id:opt.order) {
        Note n;
        require(!cancel && id>0 && loadNote(reader,id,n));
        chapter.bind(1,++index); chapter.bind(2,id); chapter.bind(3,n.revision);
        chapter.bind(4,n.manualTitle.empty()?n.title:n.manualTitle);
        chapter.bind(5,n.appearance?n.appearance->family:"");
        chapter.next(); chapter.reset();
        std::ranges::sort(n.annotations,{},&Annotation::at);
        auto mark=n.annotations.begin();
        auto span=n.spans.begin();
        int offset=0, seq=0;
        std::size_t pos=0;
        for(const auto& style:n.styles) {
            if(!(seq%256)) require(!cancel && size()<=initial+(32ull<<20));
            const auto end=n.body.find('\n',pos);
            const auto body=n.body.substr(pos,end-pos);
            const auto units=fromUtf8(body);
            const int limit=offset+static_cast<int>(units.size());
            paragraph.bind(1,index); paragraph.bind(2,++seq); paragraph.bind(3,n.blocks[seq-1]);
            paragraph.bind(4,roleCode(style)); paragraph.bind(5,static_cast<int>(style.alignment));
            paragraph.bind(6,style.depth); paragraph.bind(7,body);
            paragraph.next(); paragraph.reset();
            if(span!=n.spans.end() && span->start<limit) {
                std::vector<int> byteAt;
                for(int j=0;j<static_cast<int>(body.size());++j) {
                    const auto c=static_cast<unsigned char>(body[j]);
                    if((c&192)!=128) byteAt.push_back(j);
                    if(c>=240) byteAt.push_back(j);
                }
                byteAt.push_back(static_cast<int>(body.size()));
                for(;span!=n.spans.end() && span->start<limit;++span) {
                    run.bind(1,index); run.bind(2,seq); run.bind(3,byteAt.at(span->start-offset));
                    run.bind(4,byteAt.at(span->end-offset)); run.bind(5,static_cast<int>(span->kind));
                    int target=0;
                    std::string name;
                    if(span->kind==SpanKind::link) {
                        if(const auto found=chapterOf.find(span->value);found!=chapterOf.end()) target=found->second;
                        linked.bind(1,span->value);
                        if(linked.next()) name=linked.string(0);
                        linked.reset();
                    }
                    run.bind(6,target); run.bind(7,name);
                    run.next(); run.reset();
                }
            }
            for(;mark!=n.annotations.end() && mark->at<=limit;++mark) if(mark->question) {
                question.bind(1,index); question.bind(2,mark->at<0?0:seq);
                question.bind(3,mark->at<0?-1:mark->at-offset); question.bind(4,mark->label);
                question.next(); question.reset();
            }
            offset=limit+1;
            pos=end+1;
        }
        done=index;
        if(bytes<=(6<<20)) require(steady_clock::now()-start<seconds(2));
    }
    require(!cancel && size()<=initial+(32ull<<20));
    tx.commit();
}

// Copy in bounded chunks. Only a fully flushed file may replace an existing destination.
bool publish(const fs::path& file,const fs::path& destination,bool replace,std::atomic_bool& cancel,
             std::uint64_t byteLimit) {
    const auto temp=destination.parent_path()/(L".paperly-"+fromUtf8(newToken())+L".tmp");
    bool complete=false;
    {
        Handle source(CreateFileW(file.c_str(),GENERIC_READ,FILE_SHARE_READ,nullptr,OPEN_EXISTING,0,nullptr));
        if(!source) return false;
        Handle target(CreateFileW(temp.c_str(),GENERIC_WRITE,0,nullptr,CREATE_NEW,FILE_ATTRIBUTE_NORMAL,nullptr));
        if(!target) return false;
        char buf[65536];
        DWORD n{},w{};
        while(!cancel && ReadFile(source.get(),buf,sizeof(buf),&n,nullptr)) {
            if(!n) { complete=FlushFileBuffers(target.get())!=0; break; }
            if(n>byteLimit || !WriteFile(target.get(),buf,n,&w,nullptr) || n!=w) break;
            byteLimit-=n;
        }
    }
    if(complete && !cancel && MoveFileExW(temp.c_str(),destination.c_str(),
            MOVEFILE_WRITE_THROUGH|(replace?MOVEFILE_REPLACE_EXISTING:0))) return true;
    DeleteFileW(temp.c_str());
    return false;
}
}
