#include "voip.h"
#include <atomic>
#include <chrono>
#include <cstdlib>
#include <iostream>
#include <mutex>
#include <queue>
#include <string>
#include <thread>

static void event(const voip_event *e, void *)
{
    std::cout << "EVENT " << e->state << " call=" << e->call_id
              << " code=" << e->code << " " << e->detail << std::endl;
}

int main(int argc, char **argv)
{
    if (argc != 9) {
        std::cerr << "Usage: voip_cli ID_URI BIND_IP PUBLIC_IP SIP_PORT RTP_PORT SEND_WAV|- RECORD_WAV|- LOG\n"
                  << "Commands: dial sip:user@ip:port | answer | hangup | quit\n"
                  << "Headless null audio; Windows GUI should set null_audio=0.\n";
        return 2;
    }
    voip_config cfg = {argv[1], argv[2], argv[3], static_cast<unsigned>(std::strtoul(argv[4], nullptr, 10)),
        static_cast<unsigned>(std::strtoul(argv[5], nullptr, 10)), 1, argv[8],
        std::string(argv[6]) == "-" ? nullptr : argv[6],
        std::string(argv[7]) == "-" ? nullptr : argv[7]};
    if (voip_init(&cfg, event, nullptr)) return 1;
    std::mutex lock;
    std::queue<std::string> commands;
    std::atomic<bool> eof{false};
    std::thread input([&] {
        std::string line;
        while (std::getline(std::cin, line)) {
            { std::lock_guard<std::mutex> guard(lock); commands.push(line); }
            if (line == "quit") break;
        }
        eof = true;
    });
    bool running = true;
    while (running) {
        std::string command;
        { std::lock_guard<std::mutex> guard(lock);
          if (!commands.empty()) { command = commands.front(); commands.pop(); }
          else if (eof) running = false; }
        if (command == "quit") running = false;
        else if (command == "answer") voip_answer();
        else if (command == "hangup") voip_hangup();
        else if (command.compare(0, 5, "dial ") == 0) voip_dial(command.c_str() + 5);
        else if (!command.empty()) std::cout << "COMMAND_ERROR unknown command" << std::endl;
        if (running) voip_poll(20);
    }
    input.join();
    voip_shutdown();
    return 0;
}
