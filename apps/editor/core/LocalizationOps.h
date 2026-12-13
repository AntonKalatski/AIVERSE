// Localization operations: i18n_status, i18n_languages_add, i18n_pending, i18n_apply, i18n_fonts,
// i18n_fit_estimate, i18n_fit_check (LocalizationOps.cpp, docs/localization.md).
#pragma once
#include "Workspace.h"

namespace aiverse::editor {
void registerLocalizationOps(Workspace& ws);
// i18n_status as a function (the Studio window draws it).
Json localizationStatus(Workspace& ws, const Json& params);
}
