#define main previous_lifetime_tests
#include "test_gameloop_command_lifetime.cpp"
#undef main
#include <future>
#include <chrono>

using namespace std::chrono_literals;

void blocking_poll_wakes_only_when_callback_finishes() {
  Fixture f; f.manager.create_queue(17);
  auto cmd=f.make(); f.manager.invoke_user_command(cmd);
  auto result=std::async(std::launch::async,[&] { return f.manager.flush_results(17,1s); });
  require(result.wait_for(30ms)==std::future_status::timeout,"pending command caused an empty busy poll");
  f.tick();
  require(result.wait_for(200ms)==std::future_status::ready,"completion did not wake the poll");
  const auto rows=result.get();
  require(rows.size()==1 && rows.front()==cmd,"result was lost or duplicated");
  require(f.manager.flush_results(17).empty(),"completion published twice");
}

void early_callback_retains_response_and_error() {
  for (bool fail : {false,true}) {
    Fixture f; f.manager.create_queue(17);
    auto registration=get_async_cmd<ManeuverQuery>([&](auto* query) {
      auto* cmd=query->c;
      get_gameloop_command(query,[cmd,fail](auto*) {
        if (fail) throw std::runtime_error("early callback error");
        ManeuverQuery response; response.set_version(77);
        cmd->command_data()->M.PackFrom(response);
      });
      f.tick(); // Finish before the request wrapper's destructor runs.
      require(f.manager.flush_results(17).empty(),"published before initial handler finished");
    });
    f.manager.add_command(registration.first,registration.second);
    auto cmd=f.make(); f.manager.invoke_user_command(cmd);
    auto rows=f.manager.flush_results(17);
    require(rows.size()==1,"early completion was lost");
    if (fail) require(rows[0]->result_code().get()==ResultCode::ERROR,"initial handler erased async error");
    else {
      ManeuverQuery response;
      require(rows[0]->command_data()->M.UnpackTo(&response) && response.version()==77,"request destructor erased async response");
    }
  }
}

void closing_queue_during_poll_keeps_reader_alive() {
  Fixture f; f.manager.create_queue(17);
  std::promise<void> entered;
  auto result=std::async(std::launch::async,[&] {
    entered.set_value(); return f.manager.flush_results(17,100ms);
  });
  entered.get_future().wait(); std::this_thread::sleep_for(20ms);
  f.manager.destroy_queue(17);
  require(result.get().empty(),"closed empty queue produced results");
}

int main(int argc,char** argv) {
  int result=previous_lifetime_tests(argc,argv);
  try {
    blocking_poll_wakes_only_when_callback_finishes();
    early_callback_retains_response_and_error();
    closing_queue_during_poll_keeps_reader_alive();
    std::cout<<"PASS completion readiness, early callback, queue close\n";
  } catch(const std::exception& e) { std::cout<<"FAIL "<<e.what()<<'\n'; return 1; }
  return result;
}
