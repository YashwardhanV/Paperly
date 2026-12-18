#pragma once
#include "snapshot.h"
#include <windows.h>
#include <thread>

namespace paperly::publishing {
class Export {
public:
    ~Export();
    void open(HWND owner,const fs::path& profile,const Note& note);
    bool keyboard(MSG& msg);
    bool closing(HWND owner);
    bool active() const { return dialog_!=nullptr; }
    static void cleanup(const fs::path& profile);
private:
    static INT_PTR CALLBACK procedure(HWND,UINT,WPARAM,LPARAM);
    void start(int page);
    void tick();
    void display();
    void save();
    void choose();
    void close();
    void enable(bool ready);
    void draw(const DRAWITEMSTRUCT& item);
    HWND dialog_{};
    Options options_;
    fs::path root_,target_,profile_;
    std::thread worker_;
    std::atomic_bool cancel_{};
    enum State { idle, copying, rendering, previewing, writing, generated, published, failed, locked };
    std::atomic<State> state_{idle};
    std::atomic_int done_{};
    int page_{},count_{},height_{};
    std::vector<unsigned char> pixels_;
    bool saved_{},replace_{};
};
}
