#include "worker.h"
#include "export.h"
#include "text.h"

#include <memory>

namespace paperly {
Worker::Worker(HWND window, std::wstring profile)
    : thread_([this, window, profile = std::move(profile)] { run(window, profile); }) {}

Worker::~Worker() {
    {
        const std::lock_guard lock(mutex_);
        stopping_ = true;
    }
    ready_.notify_one();
    thread_.join();
}

void Worker::submit(Work work) {
    {
        const std::lock_guard lock(mutex_);
        if (work_ || completion_) throw std::logic_error("A storage request is already pending");
        work_ = std::move(work);
    }
    ready_.notify_one();
}

Completion Worker::receive() {
    const std::lock_guard lock(mutex_);
    auto result = std::move(completion_.value());
    completion_.reset();
    return result;
}

void Worker::run(HWND window, const std::wstring& profile) {
    std::unique_ptr<Store> store;
    bool cleaned=false;
    for (;;) {
        Work request;
        {
            std::unique_lock lock(mutex_);
            ready_.wait(lock, [this] { return stopping_ || work_.has_value(); });
            if (stopping_) return;
            request = std::move(work_.value());
            work_.reset();
        }
        Completion result;
        result.operation = request.operation;
        result.generation = request.generation;
        result.noteId = request.note.id;
        result.revisionId = request.revisionId;
        try {
            if (request.operation == Operation::restoreLibrary) {
                store.reset();
                Store::restore(dataDirectory(profile), request.path);
            } else if (!store) {
                store = std::make_unique<Store>(dataDirectory(profile));
                if (!cleaned) {
                    publishing::Export::cleanup(dataDirectory(profile));
                    cleaned=true;
                }
            }
            switch (request.operation) {
            case Operation::organize:
                result.change = request.change;
                result.change.notebook = store->organize(request.note.id, request.change);
                result.defaults = store->defaults(result.change.notebook);
                break;
            case Operation::initialize: result.defaults = store->defaults(); break;
            case Operation::defaults:
                result.defaults = request.note.appearance.value();
                store->setDefaults(request.note.notebook, result.defaults);
                break;
            case Operation::load:
                result.inboxDefaults = store->defaults();
                result.note = store->load(request.note.id);
                result.defaults = result.note ? store->defaults(result.note->notebook) : result.inboxDefaults;
                break;
            case Operation::save: result.note = store->save(request.note, request.batch, &result.commit); break;
            case Operation::saveView: store->saveView(request.note); break;
            case Operation::inbox: result.inbox = store->inbox(request.offset); break;
            case Operation::checkpoint: store->checkpoint(request.note.id); break;
            case Operation::history: result.history = store->revisions(request.note.id); break;
            case Operation::preview: result.note = store->revision(request.note.id, request.revisionId); break;
            case Operation::restoreNote:
                result.note = store->restoreVersion(request.note.id, request.revisionId, request.batch);
                break;
            case Operation::trash: store->trash(request.note.id, true); break;
            case Operation::trashList: result.inbox = store->inbox(request.offset, true); break;
            case Operation::reinstate: store->trash(request.note.id, false); break;
            case Operation::emptyTrash: store->emptyTrash(); break;
            case Operation::purge: store->purge(request.note.id); break;
            case Operation::backup: store->backup(request.path); break;
            case Operation::restoreLibrary: break;
            }
        } catch (const StoreError& error) {
            result.error = error.problem;
        } catch (...) {
            result.error = StoreProblem::other;
        }
        if (result.error && request.operation != Operation::save && request.operation != Operation::saveView) {
            result.retry = std::move(request);
        }
        {
            const std::lock_guard lock(mutex_);
            completion_ = std::move(result);
        }
        PostMessageW(window, storageMessage, 0, 0);
    }
}
}
