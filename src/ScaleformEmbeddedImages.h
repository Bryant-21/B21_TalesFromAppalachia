#pragma once

namespace b21tfa::scaleformimages {
bool Install();

class Permit {
public:
    Permit();
    ~Permit();
    Permit(const Permit&) = delete;
    Permit& operator=(const Permit&) = delete;
};
}
