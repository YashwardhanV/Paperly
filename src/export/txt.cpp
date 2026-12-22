#include "book.h"

namespace paperly::publishing {
void render(Book& book) {
    std::ofstream out;
    out.exceptions(std::ios::failbit|std::ios::badbit);
    out.open("result",std::ios::binary);
    const auto nl=book.settings.lf?"\n":"\r\n";
    for(const auto& c:book.chapters) {
        if(c.number>1) out<<nl<<nl;
        if(book.settings.notebook) out<<c.title<<nl<<nl;
        book.blocks(c.number,[&](const Block& b){
            if(b.question) out<<nl<<"Question "<<b.number<<". ";
            else if(b.number>1) out<<nl;
            if(b.style.role==Role::task) out<<(b.style.done?"[x] ":"[ ] ");
            out<<b.text;
        });
    }
    const auto bytes=out.tellp();
    out.close();
    require(bytes==static_cast<std::streamoff>(fs::file_size("result")));
}
}
