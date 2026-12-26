#pragma once

#include <filesystem>
#include <memory>
#include <string>

namespace prank {
class Controller {
public:
    Controller(std::filesystem::path package, std::filesystem::path data, unsigned bridge_port = 27404);
    ~Controller();
    Controller(const Controller&) = delete;
    Controller& operator=(const Controller&) = delete;
    unsigned start(unsigned preferred_port);
    void stop();
    unsigned port() const;
    std::string lan_url() const;

private:
    class Impl;
    std::unique_ptr<Impl> impl_;
};
}
