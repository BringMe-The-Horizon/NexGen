#pragma once

#include "ra2yrproto/ra2yr.pb.h"

#include "async_queue.hpp"
#include "command/is_command.hpp"
#include "config.hpp"
#include "ra2/abi.hpp"
#include "ra2/state_context.hpp"
#include "types.h"
#include "utility/sync.hpp"
#include "native_command_profile.hpp"

#include <google/protobuf/repeated_ptr_field.h>

#include <cstddef>

#include <functional>
#include <map>
#include <memory>
#include <mutex>

namespace util_command {
template <typename T>
struct ISCommand;
}

namespace ra2yrcpp::hooks_yr {

using gpb::RepeatedPtrField;

// General purpose data container to hold resources that need to be freed at
// game exit.
class ServiceData {
 public:
  ServiceData() = default;
  virtual ~ServiceData() = default;
};

enum class ServiceDataId : u32 {
  GAME_COMMAND = 0U,
  RECORD_TRAFFIC = 1U,
  STATE_SAVE = 2U
};

// Should this be a singleton?
struct GameDataYR {
  GameDataYR();

  ra2::abi::ABIGameMD abi;
  ra2yrproto::ra2yr::StorageValue sv;
  // Published once per frame under MainData's lock. Readers retain this
  // immutable record and copy/serialize it without holding the game lock.
  std::shared_ptr<const ra2yrproto::ra2yr::GameState> published_state;
  std::unique_ptr<ra2::StateContext> ctx{nullptr};
  util::AtomicVariable<bool> game_paused{false};
};

/// Singleton
class MainData {
 public:
  void initialize_service_datas();
  void deinitialize_service_datas();
  GameDataYR* data();
  static MainData& get();
  static util::acquire_t<MainData, std::recursive_mutex> acquire();
  static void lock();
  static void unlock();
  std::map<ServiceDataId, std::unique_ptr<ServiceData>>& service_datas();
  void update_config(const ra2yrcpp::config::Config& cfg);

 private:
  static MainData* instance_;
  // TODO: Explain rationale behind recursive mutex
  static std::recursive_mutex lock_;
  std::unique_ptr<GameDataYR> data_;
  std::map<ServiceDataId, std::unique_ptr<ServiceData>> service_datas_;
  MainData();
  ~MainData();
};

class GameDataInterface : public ServiceData {
 public:
  using tc_t = RepeatedPtrField<ra2yrproto::ra2yr::ObjectTypeClass>;
  ra2::abi::ABIGameMD* abi();
  ra2yrproto::ra2yr::GameState* game_state();
  ra2yrproto::ra2yr::PrerequisiteGroups* prerequisite_groups();
  tc_t* type_classes();
  ra2::StateContext* get_state_context();
  GameDataYR* data();

 private:
  // NB. cyclic dependency
  GameDataYR* data_{nullptr};
};

class GameCommandData : public GameDataInterface {
 public:
  using work_t = std::function<void()>;
  static constexpr auto id = ServiceDataId::GAME_COMMAND;

  GameCommandData();
  void put_work(work_t fn);
  void put_observation(work_t fn);
  bool observations_only() const { return !has_action && !work.empty(); }
  void consume_work();

  // Get global instance
  static GameCommandData* get();
  static std::unique_ptr<GameCommandData> create();

 private:
  // Inspected with MainData locked, including during service teardown.
  async_queue::AsyncQueue<work_t> work;
  bool has_action = false;
};

// Kept at the engine boundary so command-lifetime tests can supply a frame.
int native_command_frame();

template <typename T>
void get_gameloop_command(ra2yrcpp::command::ISCommand<T>* Q,
                          std::function<void(GameCommandData*)> fn, bool observation = false) {
  // ExitGameLoop destroys the service queue under the same recursive lock.
  // Keep service lookup and enqueue atomic with respect to that teardown.
  auto [mut, main] = MainData::acquire();
  auto* ctx = GameCommandData::get();
  Q->async();
  // The connection's result queue can disappear before the next game tick.
  // Let queued work own the command until execution (or queue destruction).
  auto cmd = Q->c->shared_from_this();
  cmd->set_async_handler([ctx, fn](auto*) { fn(ctx); });
  auto task = [cmd]() {
    if (!native_command_profile::enabled()) {
      cmd->run_async_handler();
      return;
    }
    // The response replaces M, so retain the request type before execution.
    const auto type = cmd->command_data()->M.type_url();
    const int frame = native_command_frame();
    const auto start = native_command_profile::Clock::now();
    cmd->run_async_handler();
    native_command_profile::record(frame, type, start, !cmd->error_message().empty());
  };
  if (observation) ctx->put_observation(std::move(task));
  else ctx->put_work(std::move(task));
}

};  // namespace ra2yrcpp::hooks_yr
