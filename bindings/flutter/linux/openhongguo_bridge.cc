#include "openhongguo_bridge.h"

#include <utility>

namespace openhongguo {
namespace linux_bridge {

// ---------- Bridge ----------

Bridge::Bridge(GoApi api, std::shared_ptr<ResultSink> sink,
               std::shared_ptr<const void> keep_alive, int worker_count,
               size_t request_queue_limit)
    : api_(api),
      sink_(std::move(sink)),
      keep_alive_(std::move(keep_alive)),
      pool_(worker_count, request_queue_limit) {}

std::shared_ptr<Bridge> Bridge::Create(GoApi api,
                                      std::shared_ptr<ResultSink> sink,
                                      std::shared_ptr<const void> keep_alive,
                                      int worker_count,
                                      size_t request_queue_limit) {
  auto bridge = std::shared_ptr<Bridge>(new Bridge(
      api, std::move(sink), std::move(keep_alive), worker_count,
      request_queue_limit));
  bridge->pool_.Start();
  bridge->control_.Start();
  return bridge;
}

Bridge::~Bridge() {
  closing_.store(true);
  pool_.Stop();
  control_.Stop();
}

std::string Bridge::TakeString(char* value) {
  std::string out = value != nullptr ? value : "";
  if (value != nullptr && api_.free_string != nullptr) {
    api_.free_string(api_.user_data, value);
  }
  return out;
}

void Bridge::PostJson(const JsonCallback& callback, std::string json) {
  if (!callback || closing_.load()) {
    return;
  }
  auto sink = sink_;
  sink->Post(
      [callback, json = std::move(json)]() mutable { callback(std::move(json)); });
}

void Bridge::PostVoid(const Completion& completion) {
  if (!completion || closing_.load()) {
    return;
  }
  auto sink = sink_;
  sink->Post([completion]() { completion(); });
}

void Bridge::PostRelease(int client, Completion completion) {
  GoApi api = api_;
  auto sink = sink_;
  auto keep_alive = keep_alive_;
  control_.Post([api, sink, keep_alive, client,
                 completion = std::move(completion)]() mutable {
    api.release_client(api.user_data, client);
    if (completion) {
      sink->Post([completion]() { completion(); });
    }
  });
}

void Bridge::CreateClient(std::string profile_path, std::string config_json,
                          JsonCallback callback) {
  if (closing_.load()) {
    PostJson(callback, ReleasedClientJson());
    return;
  }
  if (!available()) {
    PostJson(callback, ErrorJson("UNKNOWN",
                                 "openhongguo Linux bridge: native library "
                                 "is unavailable"));
    return;
  }
  JsonCallback fallback = callback;
  auto self = shared_from_this();
  auto task = [self, profile_path = std::move(profile_path),
               config_json = std::move(config_json),
               callback = std::move(callback)]() mutable {
    if (self->closing_.load()) {
      return;
    }
    char* raw = self->api_.create_client(self->api_.user_data,
                                         profile_path.c_str(),
                                         config_json.c_str());
    std::string json = self->TakeString(raw);
    const int id = ClientIdOf(json);
    if (id <= 0) {
      self->PostJson(callback, std::move(json));
      return;
    }
    auto entry = std::make_shared<ClientEntry>(id);
    bool release_now = false;
    {
      std::lock_guard<std::mutex> lock(self->clients_mutex_);
      if (self->closing_.load()) {
        release_now = true;
      } else {
        self->clients_[id] = entry;
      }
    }
    if (release_now) {
      self->api_.release_client(self->api_.user_data, id);
      return;
    }
    self->PostJson(callback, std::move(json));
  };
  const PostResult posted = pool_.Post(std::move(task));
  if (posted == PostResult::kQueueFull) {
    PostJson(fallback, OverloadJson());
  } else if (posted == PostResult::kStopped) {
    PostJson(fallback, ReleasedClientJson());
  }
}

void Bridge::Call(int client, std::string method, std::string args_json,
                  JsonCallback callback) {
  if (closing_.load()) {
    PostJson(callback, ReleasedClientJson());
    return;
  }
  if (!available()) {
    PostJson(callback, ErrorJson("UNKNOWN",
                                 "openhongguo Linux bridge: native library "
                                 "is unavailable"));
    return;
  }
  std::shared_ptr<ClientEntry> entry;
  {
    std::lock_guard<std::mutex> lock(clients_mutex_);
    const auto it = clients_.find(client);
    if (it != clients_.end()) {
      entry = it->second;
      entry->in_flight.fetch_add(1);
    }
  }
  if (entry == nullptr) {
    PostJson(callback, ReleasedClientJson());
    return;
  }
  JsonCallback fallback = callback;
  auto self = shared_from_this();
  auto task = [self, entry, method = std::move(method),
               args_json = std::move(args_json),
               callback = std::move(callback)]() mutable {
    if (self->closing_.load()) {
      self->FinishInFlight(entry);
      return;
    }
    char* raw = self->api_.call(self->api_.user_data, entry->id,
                                method.c_str(), args_json.c_str());
    std::string json = self->TakeString(raw);
    self->PostJson(callback, std::move(json));
    self->FinishInFlight(entry);
  };
  const PostResult posted = pool_.Post(std::move(task));
  if (posted != PostResult::kAccepted) {
    FinishInFlight(entry);
    PostJson(fallback, posted == PostResult::kQueueFull ? OverloadJson()
                                                        : ReleasedClientJson());
  }
}

void Bridge::FinishInFlight(const std::shared_ptr<ClientEntry>& entry) {
  Completion completion;
  bool should_release = false;
  {
    std::lock_guard<std::mutex> lock(entry->mutex);
    const int previous = entry->in_flight.fetch_sub(1);
    if (previous <= 0) {
      entry->in_flight.store(0);
      return;
    }
    if (entry->pending_release && previous == 1) {
      should_release = true;
      completion = std::move(entry->release_completion);
    }
  }
  if (!should_release) {
    return;
  }
  // 统一走控制线程，保证无论 FinishInFlight 是在 worker 还是 GTK 线程
  // 触发，Go 的 release 都不会落在 GTK 线程。
  PostRelease(entry->id, std::move(completion));
}

void Bridge::ReleaseClient(int client, Completion completion) {
  if (closing_.load()) {
    return;
  }
  std::shared_ptr<ClientEntry> entry;
  {
    std::lock_guard<std::mutex> lock(clients_mutex_);
    const auto it = clients_.find(client);
    if (it == clients_.end()) {
      // 释放锁后再回投；这里没有 Go 调用。
    } else {
      entry = it->second;
      clients_.erase(it);
      bool drained = false;
      {
        std::lock_guard<std::mutex> entry_lock(entry->mutex);
        entry->pending_release = true;
        drained = entry->in_flight.load() == 0;
        if (!drained) {
          entry->release_completion = completion;
        }
      }
      if (drained) {
        // 在 clients_mutex_ 内投递，保证 Shutdown 的 Stop 排在它之后。
        PostRelease(entry->id, std::move(completion));
      }
    }
  }
  if (entry == nullptr) {
    PostVoid(completion);
  }
}

void Bridge::Shutdown() {
  if (closing_.exchange(true)) {
    return;
  }
  std::vector<int> idle;
  {
    std::lock_guard<std::mutex> lock(clients_mutex_);
    for (const auto& pair : clients_) {
      const auto& entry = pair.second;
      bool drained = false;
      {
        std::lock_guard<std::mutex> entry_lock(entry->mutex);
        entry->pending_release = true;
        drained = entry->in_flight.load() == 0;
      }
      if (drained) {
        idle.push_back(entry->id);
      }
    }
    clients_.clear();
    if (!idle.empty()) {
      GoApi api = api_;
      auto keep_alive = keep_alive_;
      control_.Post([api, keep_alive, clients = std::move(idle)] {
        for (const int client : clients) {
          api.release_client(api.user_data, client);
        }
      });
    }
    // 控制线程不在这里 Stop：在途调用结束后还要通过 FinishInFlight 把
    // release 投进来；Bridge 析构时 Stop 会排空队列再退出。
  }
  // 排队任务不再发起 Go 调用（worker 取出后走取消分支）；在途任务继续
  // 跑完并在 FinishInFlight 里释放客户端。
  pool_.Stop();
}

}  // namespace linux_bridge
}  // namespace openhongguo
