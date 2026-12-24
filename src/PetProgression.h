#pragma once

#include <nlohmann/json.hpp>

namespace b21tfa::pets::progression {
void Install(const nlohmann::json& catalog);
bool Available();
void Open(nlohmann::json data);
void Update(nlohmann::json data);
void Close();
}
