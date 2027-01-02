/*
===========================================================================
Copyright (C) 2025 the OpenMoHAA team

This file is part of OpenMoHAA source code.

OpenMoHAA source code is free software; you can redistribute it
and/or modify it under the terms of the GNU General Public License as
published by the Free Software Foundation; either version 2 of the License,
or (at your option) any later version.

OpenMoHAA source code is distributed in the hope that it will be
useful, but WITHOUT ANY WARRANTY; without even the implied warranty of
MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
GNU General Public License for more details.

You should have received a copy of the GNU General Public License
along with OpenMoHAA source code; if not, write to the Free Software
Foundation, Inc., 51 Franklin St, Fifth Floor, Boston, MA  02110-1301  USA
===========================================================================
*/

// main.cpp: The launcher

#include "launch.h"

#include <iostream>
#include <cstring>
#include <string>
#include <vector>

const char *targetGameList[] = {"Base", "Spearhead", "Breakthrough"};

const BrutalOption brutalOptions[] = {
    {"cg_gore",              "Gore wounds",                                       1},
    {"cg_bloodFX",           "Blood droplets and stains",                         1},
    {"cg_bloodRuns",         "Blood running down walls",                          1},
    {"cg_ragdolls",          "Ragdolls",                                          1},
    {"cg_ragdollLiving",     "Active ragdolls on the living",                     1},
    {"cg_ragdollDyingFight", "Dying soldiers fight on",                           1},
    {"cg_playerBody",        "Your body in first person",                         1},
    {"cg_hudBody",           "Your silhouette with wounds in place of the health bar", 1},
    {"cg_gorePlayer",        "Rounds cut through your own body",                  1},
    {"cg_xrayKill",          "Sniper kill cam",                                   1},
    {"cg_xrayRealRound",     "Kill cam rounds stopped by bone, as real ones are", 1},
    {"cg_xrayInspect",       "Kill cam slows at each organ and bone and names the wound", 1},
    {"g_organDamage",        "Organ damage",                                      1},
    {"cg_organVoices",       "Wounded men's voices",                              1},
    {"g_organKillDowned",    "Men down for good count as killed",                 1},
    {"g_handDisarm",         "Shot hands drop their weapon",                      1},
    {"g_surrender",          "Men with both hands shot give up",                  1},
    {"g_prone",              "Prone (Z)",                                         1},
    {"cg_warCrimes",         "War crimes",                                        1},
    {"g_cure",               "Advanced medical system (N)",                       0},
    {"cg_goreAnatomy",       "Z-Anatomy bones and organs (off: the old ones)",    1},
    {"cg_goreTissue",        "Z-Anatomy muscles and big vessels, torn and named", 1},
    {"cg_cureAnim",          "Treatment animations at the wound (medical menu)", 1},
    {"cg_cureKit",           "Real 1944 medical kit models in the treatments", 1},
    {"g_squadCarry",         "Your men go with you into the next level",          1},
    {"g_squadOrders",        "Hold fire order for your men (B)",                  1},
};
const int brutalNumOptions = sizeof(brutalOptions) / sizeof(brutalOptions[0]);

int main(int argc, const char *argv[])
{
    std::vector<std::string> argumentList;
#if !defined(DEDICATED) || !DEDICATED
    const char *programName = "openmohaa" DLL_SUFFIX EXE_EXT;
#else
    const char *programName = "omohaaded" DLL_SUFFIX EXE_EXT;
#endif

    argumentList.push_back("+set");
    argumentList.push_back("com_target_game");
    argumentList.push_back(std::to_string(TARGET_GAME));

#if !defined(DEDICATED) || !DEDICATED
    {
        std::vector<int> values;
        if (!ChooseOptions(GetProgramLocation(), values)) {
            return 0;
        }
        for (int i = 0; i < brutalNumOptions && i < (int)values.size(); i++) {
            argumentList.push_back("+set");
            argumentList.push_back(brutalOptions[i].cvar);
            argumentList.push_back(std::to_string(values[i]));
        }
    }
#endif

    for (size_t i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "-nooptions")) {
            continue; // (the launcher's own)
        }
        argumentList.push_back(argv[i]);
    }

    std::cout << "Using the target game: " << targetGameList[TARGET_GAME] << std::endl;
    std::cout << std::endl;
    std::cout << "Expected program name: " << programName << std::endl;

    const std::filesystem::path programLocation = GetProgramLocation();
    const std::filesystem::path programPath     = programLocation / programName;

    std::cout << "Program location: " << programLocation << std::endl;
    std::cout << "Expected path: " << programPath << std::endl;

    LaunchProgram(programPath, argumentList);

    return 0;
}
