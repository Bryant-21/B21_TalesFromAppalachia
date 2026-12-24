#pragma once

namespace b21tfa::leveled {

// The ref a roll's "target" conditions run on. A harvest pushes its harvester;
// otherwise an LVLI targets the player and an LVLN none.
template <class Ref>
Ref* RollTarget(Ref* pushed, bool itemList, Ref* player)
{
    if (pushed) return pushed;
    return itemList ? player : nullptr;
}

}
