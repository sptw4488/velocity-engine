#pragma once

#include "velocity/config.h"

#include <string>
#include <vector>

namespace velocity {

struct ProfileSetting {
    std::string key;
    std::string value;
    std::string explanation;
};

struct ProfileInfo {
    ProfileId id;
    std::string name;
    std::string summary;
    std::string default_profile;
    std::vector<ProfileSetting> settings;
    std::vector<std::string> limitations;
};

std::vector<ProfileInfo> list_profiles();
const ProfileInfo* find_profile(ProfileId id);
std::string profile_info_to_text(const ProfileInfo& info);

} // namespace velocity
