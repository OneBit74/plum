// SPDX-License-Identifier: MPL-2.0
#pragma once

#include <memory>
#include <string>

#include "file_dialogs.hpp"

namespace plum::detail {

/// Dialogs of a free desktop. In this order: the desktop portal (org.freedesktop.portal
/// .FileChooser over D-Bus, with libdbus from `dbusLibrary` when that can be loaded), then
/// the programs zenity and kdialog (kdialog first on KDE). Everything on a thread per dialog.
/// Nothing here is Linux's own, so that the tests run it on macOS too.
[[nodiscard]] std::unique_ptr<ISystemDialogs> makeDesktopDialogs(std::string dbusLibrary);

}  // namespace plum::detail
