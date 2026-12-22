#pragma once
#include "snapshot.h"
#include <windows.h>
#include <thread>
#include <vector>

namespace paperly::publishing {
// The export engine both interfaces share: the classic dialogs (chrome=classic) and U4's
// Export sheet. A job is a private folder under the profile's exports directory.
fs::path createJob(const fs::path& profile, const std::string& id);
// Runs the format's helper in a job object: page -1 writes the result, page n renders PDF page n.
void runHelper(const fs::path& root, int format, int page, std::atomic_bool& cancel);
// Rewrites a copied job's options and drops the helper's earlier output, for a new render.
void retune(const fs::path& root, const Options& options);
struct PagePixels {
    int count{}, height{};
    std::vector<unsigned char> pixels;  // 1050 pixels wide, 32-bit, top-down
    int warningChapter{}, warningBlock{};
};
PagePixels readPage(const fs::path& root);
void drawPage(HDC dc, const RECT& area, const PagePixels& page, COLORREF background);
// Shows the TXT result or one EPUB chapter in a read-only Rich Edit; returns the status line.
// chapters is set to the number of EPUB chapters.
std::wstring showText(HWND view, const fs::path& root, const Options& options, int chapter, bool large, bool narrow,
                      int& chapters);
const wchar_t* formatExtension(int format);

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
