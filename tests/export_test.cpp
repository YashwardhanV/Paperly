#include "snapshot.h"
#include "store.h"
#include "text.h"
#include <iostream>

using namespace paperly;
using namespace paperly::publishing;

void verify(const fs::path& base) {
    Store store(base);
    Note a{0,0,"first","😃 bold\n\tü  \n","A"};
    a.spans={{3,7,SpanKind::strong,{}}};
    a.annotations={{1+2,true,"Question"},{-1,true,"Detached",u"context"}};
    a=store.save(a,"save-one");
    Note b{0,0,"second","Two","B"};
    b.styles={{Role::task,Alignment::start,1,true}};
    b=store.save(b,"save-two");
    auto c=store.save(Note{0,0,"third","Three","C"},"save-three");
    b.spans={{0,1,SpanKind::link,std::to_string(a.id)},{1,2,SpanKind::link,std::to_string(c.id)},{2,3,SpanKind::link,"999"}};
    b=store.save(b,"save-links");
    store.trash(c.id,true);
    const auto selected=list(base,1,a.id);
    require(selected.entries.size()==2 && selected.entries[0].detached.size()==1);
    auto reader=pin(base);
    // Commit a reorder, edit and deletion after the first read and before a single block is copied.
    store.organize(b.id,{Mutation::up,1});
    require(list(base,1,a.id).entries[0].id==b.id);
    b.body="Changed";
    store.save(b,"new-b");
    store.trash(a.id,true);
    Options opts;
    opts.title="Selection";
    opts.order={a.id,b.id};
    std::atomic_bool cancel{};
    std::atomic_int done{};
    snapshot(reader.get(),base,opts,cancel,done);
    reader.reset();
    auto db=openJob(base);
    Statement titles(db.get(),"SELECT title,rev FROM chapters ORDER BY seq");
    require(titles.next() && titles.string(0)=="A" && titles.number(1)==a.revision);
    require(titles.next() && titles.string(0)=="B" && titles.number(1)==b.revision && !titles.next());
    Statement text(db.get(),"SELECT body,role,depth FROM paragraphs WHERE chapter=2");
    require(text.next() && text.string(0)=="Two" && text.number(1)==lastRoleCode && text.number(2)==1);
    Statement span(db.get(),"SELECT start,stop FROM runs WHERE kind=1");
    require(span.next() && span.number(0)==5 && span.number(1)==9);
    // Links name the note as this export sees it, and its chapter when it has one.
    Statement links(db.get(),"SELECT chapter,start,stop,target,name FROM runs WHERE kind=3 ORDER BY chapter,start");
    require(links.next() && links.number(0)==2 && links.number(1)==0 && links.number(2)==1 && links.number(3)==1 && links.string(4)=="A");
    require(links.next() && links.number(1)==1 && links.number(3)==0 && links.string(4)=="C");
    require(links.next() && links.number(1)==2 && links.number(3)==0 && links.string(4).empty() && !links.next());
    const auto dest=base/"previous.txt", source=base/"result";
    std::ofstream(dest)<<"previous";
    std::ofstream(source)<<std::string(200000,'z');
    const auto old=[&]{std::string value; std::ifstream(dest)>>value; return value=="previous";};
    require(!publish(source,dest,true,cancel,65536) && old()); // one complete chunk, then out of space
    require(!publish(source,dest,false,cancel) && old()); // destination appeared after the picker
    cancel=true;
    require(!publish(source,dest,true,cancel) && old());
    cancel=false;
    require(publish(source,dest,true,cancel) && fs::file_size(dest)==200000);
    for(const auto& f:fs::directory_iterator(base)) require(f.path().extension()!=".tmp");
}

int main() {
    const auto dir=fs::temp_directory_path()/newToken();
    try {
        fs::create_directory(dir);
        verify(dir);
        fs::remove_all(dir);
        return 0;
    } catch(...) {
        std::cerr<<"Export snapshot or publication contract failed\n";
        fs::remove_all(dir);
        return 1;
    }
}
