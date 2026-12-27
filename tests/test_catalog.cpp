#include "tweak_catalog.hpp"

#include <cstring>
#include <iostream>
#include <set>
#include <string>

int main()
{
    bool okay = TWEAK_COUNT == 78;
    std::set<std::string> ids;
    for (size_t index = 0; index < TWEAK_COUNT; ++index) {
        const auto& tweak = TWEAK_CATALOG[index];
        okay = tweak.id && *tweak.id && tweak.label && *tweak.label &&
               tweak.category && *tweak.category && tweak.prerequisites &&
               tweak.verification && tweak.restoration &&
               ids.insert(tweak.id).second && okay;
    }
    okay = std::strcmp(TWEAK_CATALOG[0].id, "power_plan") == 0 &&
           std::strcmp(TWEAK_CATALOG[59].id, "pause_update_downloads") == 0 &&
           std::strcmp(TWEAK_CATALOG[60].id, "adaptive_background_cpu") == 0 &&
           std::strcmp(TWEAK_CATALOG[74].id, "wifi_low_roaming") == 0 &&
           std::strcmp(TWEAK_CATALOG[75].id, "filterkeys_delay_off") == 0 &&
           std::strcmp(TWEAK_CATALOG[76].id, "windowed_flip_model") == 0 &&
           std::strcmp(TWEAK_CATALOG[77].id, "delivery_sharing_off") == 0 && okay;
    for (size_t index : {8, 9, 10, 45, 55, 75, 76})
    {
        okay = !TWEAK_CATALOG[index].default_enabled &&
               !TWEAK_CATALOG[index].apply_all && okay;
    }
    for (const auto& tweak : TWEAK_CATALOG) {
        const std::string id = tweak.id;
        okay = id.find("mouse") == std::string::npos && okay;
    }
    if (!okay) std::cerr << "Catalog test failed\n";
    return okay ? 0 : 1;
}
