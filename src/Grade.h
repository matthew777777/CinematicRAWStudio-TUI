// SPDX-License-Identifier: Apache-2.0
//
// Saved grades: one per take in a sidecar file ("take.craw.grade.json", or the
// config folder when the take's folder is read-only), and named presets.
#pragma once

#include "Develop.h"

#include <string>
#include <vector>

namespace craw::tui {

// The look a take is developed with; export format, gamut and transfer are not part of it.
struct Grade {
    double exposure = 0, temperature = 0, tint = 0, contrast = 1, saturation = 1;
    double highlights = 0, shadows = 0, blacks = 0, denoise = 0;

    bool operator==(const Grade&) const = default;
    bool neutral() const { return *this == Grade{}; }
    void applyTo(DevelopSettings& s) const;
    static Grade of(const DevelopSettings& s);
};

std::string gradeToJson(const Grade& g);
// Missing keys keep their neutral values; false unless `json` is an object.
bool gradeFromJson(const std::string& json, Grade& out);

// The folder for presets and fallback grades: CRAW_TUI_CONFIG, else
// %APPDATA%\craw-tui on Windows, $XDG_CONFIG_HOME/craw-tui or ~/.config/craw-tui.
std::string configDir();

std::string gradeSidecarPath(const std::string& take);
// Loads the take's grade (sidecar first, then the config folder). False: none saved.
bool loadGrade(const std::string& take, Grade& out);
// Saves it beside the take, else in the config folder; a neutral grade removes
// both files. Returns the path written ("" for neutral), or throws on failure.
std::string saveGrade(const std::string& take, const Grade& g);

std::vector<std::string> listPresets();  // names, sorted
bool loadPreset(const std::string& name, Grade& out);
// Letters, digits, space, '-', '_' and '.' only; throws for other names.
void savePreset(const std::string& name, const Grade& g);

}  // namespace craw::tui
