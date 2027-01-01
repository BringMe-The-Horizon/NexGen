// Real server close/response race. The Python driver controls the handshake.
#include "asio_utils.hpp"
#include "websocket_server.hpp"
#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <thread>

using namespace std::chrono_literals;
int main(int argc,char** argv) {
  const unsigned port=argc>1?unsigned(std::atoi(argv[1])):14621;
  std::atomic<int> blocked{-1};
  std::atomic<bool> released{false},finished{false};
  std::thread([] {std::this_thread::sleep_for(45s);std::_Exit(124);}).detach();
  {
    ra2yrcpp::asio_utils::IOService service;
    ra2yrcpp::websocket_server::WebsocketServer::Callbacks callbacks;
    callbacks.accept=[](int) {};
    callbacks.close=[&](int id) {if(id==blocked.load())released.store(true);};
    callbacks.receive=[&](int id,std::string* payload) {
      const auto request=*payload;
      if(request=="block") {
        released.store(false);blocked.store(id);
        std::printf("BLOCKED %d\n",id);std::fflush(stdout);
        while(!released.load())std::this_thread::sleep_for(1ms);
      }
      if(request=="finish")finished.store(true);
      return request;
    };
    ra2yrcpp::websocket_server::WebsocketServer server(
        {"127.0.0.1",port,32,"127.0.0.1"},&service,callbacks);
    service.post([&] {server.start();});
    std::puts("READY");std::fflush(stdout);
    while(!finished.load())std::this_thread::sleep_for(1ms);
    server.shutdown();
  }
  std::puts("STOPPED");std::fflush(stdout);
  return 0;
}
