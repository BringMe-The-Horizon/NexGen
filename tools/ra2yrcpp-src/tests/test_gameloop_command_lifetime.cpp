// Standalone regression: real command manager and get_gameloop_command header,
// with a fake game service at the engine boundary. No game or DLL is loaded.
#include "hooks_yr.hpp"
#include "ra2yrproto/commands_yr.pb.h"

#include <atomic>
#include <functional>
#include <iostream>
#include <memory>
#include <stdexcept>
#include <string>
#include <thread>

namespace {
std::recursive_mutex game_mutex;
ra2yrcpp::hooks_yr::GameCommandData* service = nullptr;

void require(bool value, const char* message) {
  if (!value) throw std::runtime_error(message);
}
}  // namespace

namespace ra2yrcpp::hooks_yr {
// These are the only substituted functions: engine-owned service lookup,
// lifetime lock, and game tick. The work queue itself is the production queue.
util::acquire_t<MainData, std::recursive_mutex> MainData::acquire() {
  return util::acquire(static_cast<MainData*>(nullptr), &game_mutex);
}
GameCommandData::GameCommandData() = default;
int native_command_frame() { return 123; }
GameCommandData* GameCommandData::get() {
  if (!service) throw std::out_of_range("game service is gone");
  return service;
}
void GameCommandData::put_work(work_t fn) {
  has_action = true;
  put_observation(std::move(fn));
}
void GameCommandData::put_observation(work_t fn) { work.push(std::move(fn)); }
void GameCommandData::consume_work() {
  const auto items = work.pop(0, duration_t{0});
  has_action = false;
  for (const auto& fn : items) fn();
}
}  // namespace ra2yrcpp::hooks_yr

namespace {
using ra2yrcpp::command::CommandManager;
using ra2yrcpp::command::ISArg;
using ra2yrcpp::command::ResultCode;
using ra2yrcpp::command::get_async_cmd;
using ra2yrcpp::command::iservice_cmd;
using ra2yrcpp::hooks_yr::GameCommandData;
using ra2yrcpp::hooks_yr::get_gameloop_command;
using ra2yrproto::commands::ManeuverQuery;

struct Fixture {
  CommandManager<ISArg> manager;
  std::unique_ptr<GameCommandData> game = std::make_unique<GameCommandData>();
  std::string name;
  int executions = 0;
  bool fail_callback = false;
  bool observation = false;

  Fixture() {
    service = game.get();
    auto registration = get_async_cmd<ManeuverQuery>([this](auto* query) {
      auto* cmd = query->c;
      get_gameloop_command(query, [this, cmd](auto* ctx) {
        require(ctx == game.get(), "callback used the wrong service");
        require(cmd->pending().get(), "command was not pending");
        ++executions;
        if (fail_callback) throw std::runtime_error("intentional callback error");
        ManeuverQuery response;
        cmd->command_data()->M.PackFrom(response);
      }, observation);
    });
    name = registration.first;
    manager.add_command(registration.first, registration.second);
  }

  ~Fixture() { service = nullptr; }

  std::shared_ptr<iservice_cmd> make(bool discard = false) {
    ISArg args{};
    args.M.PackFrom(ManeuverQuery());
    auto cmd = manager.make_command(name, std::move(args), 17);
    cmd->discard_result().store(discard);
    return cmd;
  }

  void tick() {
    std::lock_guard<std::recursive_mutex> lock(game_mutex);
    game->consume_work();
  }

  void close_game() {
    std::lock_guard<std::recursive_mutex> lock(game_mutex);
    service = nullptr;
    game.reset();
  }
};

void removed_results_queue() {
  Fixture f;
  f.manager.create_queue(17);
  auto cmd = f.make();
  std::weak_ptr<iservice_cmd> weak = cmd;
  f.manager.invoke_user_command(std::move(cmd));
  f.manager.destroy_queue(17);
  require(!weak.expired(), "destroy_queue freed an unexecuted game command");
  f.tick();
  require(f.executions == 1, "callback did not execute exactly once");
  require(weak.expired(), "executed callback leaked its command");
}

void discarded_result() {
  Fixture f;
  auto cmd = f.make(true);
  std::weak_ptr<iservice_cmd> weak = cmd;
  f.manager.invoke_user_command(std::move(cmd));
  require(!weak.expired(), "discard_result freed an unexecuted game command");
  f.tick();
  require(f.executions == 1 && weak.expired(), "discarded command lifetime failed");
}

void missing_results_queue() {
  Fixture f;
  auto cmd = f.make();
  std::weak_ptr<iservice_cmd> weak = cmd;
  f.manager.invoke_user_command(std::move(cmd));
  require(!weak.expired(), "missing result queue freed an unexecuted command");
  f.tick();
  require(f.executions == 1 && weak.expired(), "missing queue command lifetime failed");
}

void callback_exception() {
  Fixture f;
  f.fail_callback = true;
  f.manager.create_queue(17);
  auto cmd = f.make();
  f.manager.invoke_user_command(cmd);
  f.tick();
  require(!cmd->pending().get(), "exception left command pending");
  require(cmd->result_code().get() == ResultCode::ERROR, "exception lost error status");
  require(cmd->error_message() == "intentional callback error", "exception lost error text");
  auto result = f.manager.flush_results(17);
  require(result.size() == 1 && result.front() == cmd, "failed command cannot be polled");
}

void game_exit_cancels_queued_work() {
  Fixture f;
  auto cmd = f.make(true);
  std::weak_ptr<iservice_cmd> weak = cmd;
  f.manager.invoke_user_command(std::move(cmd));
  require(!weak.expired(), "command did not survive until game exit");
  f.close_game();
  require(weak.expired() && f.executions == 0, "game exit leaked or ran cancelled work");
}

void mixed_queue_waits_for_regular_tick() {
  Fixture f;
  require(!f.game->observations_only(), "empty queue asked for another batch");
  f.observation = true;
  f.manager.invoke_user_command(f.make(true));
  require(f.game->observations_only(), "observation was treated as an action");
  f.observation = false;
  f.manager.invoke_user_command(f.make(true));
  f.observation = true;
  f.manager.invoke_user_command(f.make(true));
  require(!f.game->observations_only(), "observation hid an earlier action");
  require(f.executions == 0, "queued work ran early");
  f.tick();
  require(!f.game->observations_only() && f.executions == 3, "mixed queue lost work");
  f.manager.invoke_user_command(f.make(true));
  require(f.game->observations_only(), "old action blocked a fresh observation");
  f.tick();
  require(f.executions == 4, "fresh observation did not run");
}

void recursive_game_lock() {
  Fixture f;
  std::lock_guard<std::recursive_mutex> lock(game_mutex);
  auto cmd = f.make(true);
  f.manager.invoke_user_command(std::move(cmd));
  f.tick();
  require(f.executions == 1, "caller already holding game lock could not enqueue");
}

void exit_serializes_service_lookup() {
  Fixture f;
  auto cmd = f.make(true);
  std::unique_lock<std::recursive_mutex> lock(game_mutex);
  std::atomic_bool started{false};
  std::thread worker([&] {
    started.store(true);
    f.manager.invoke_user_command(cmd);
  });
  while (!started.load()) std::this_thread::yield();
  f.close_game();
  lock.unlock();
  worker.join();
  require(cmd->result_code().get() == ResultCode::ERROR, "post-exit lookup must reject safely");
  require(f.executions == 0, "post-exit callback unexpectedly ran");
}
}  // namespace

int main(int argc, char** argv) {
  const std::pair<const char*, void (*)()> cases[] = {
      {"removed_results_queue", removed_results_queue},
      {"discarded_result", discarded_result},
      {"missing_results_queue", missing_results_queue},
      {"callback_exception", callback_exception},
      {"game_exit_cancels_queued_work", game_exit_cancels_queued_work},
      {"mixed_queue_waits_for_regular_tick", mixed_queue_waits_for_regular_tick},
      {"recursive_game_lock", recursive_game_lock},
      {"exit_serializes_service_lookup", exit_serializes_service_lookup},
  };
  int failures = 0;
  int count = 0;
  for (const auto& item : cases) {
    // Old-code comparison stops before dereferencing any already-freed command.
    if (argc > 1 && std::string(argv[1]) == "--lifetime-only" &&
        std::string(item.first) != "removed_results_queue" &&
        std::string(item.first) != "discarded_result" &&
        std::string(item.first) != "missing_results_queue" &&
        std::string(item.first) != "game_exit_cancels_queued_work") continue;
    ++count;
    try {
      item.second();
      std::cout << "PASS " << item.first << '\n';
    } catch (const std::exception& e) {
      ++failures;
      std::cout << "FAIL " << item.first << ": " << e.what() << '\n';
    }
  }
  std::cout << "cases=" << count << " failures=" << failures << '\n';
  return failures ? 1 : 0;
}
