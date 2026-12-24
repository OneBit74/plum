// SPDX-License-Identifier: MPL-2.0
#pragma once

#include <fruit/fruit.h>

#include "plum/platform/clipboard.hpp"
#include "plum/platform/file_dialog.hpp"
#include "plum/platform/menu.hpp"
#include "plum/platform/url_opener.hpp"
#include "plum/platform/window.hpp"

namespace plum {

/// Binds IWindow and IClipboard to one GLFW window (the main window) and IWindowSystem to
/// the GLFW window system that made it (more windows, polling all of them), and
/// IFileDialogs to the system's dialogs, ISystemMenu to its menu bar and IUrlOpener to its
/// browser. The caller must provide a WindowConfig.
fruit::Component<fruit::Required<WindowConfig>, IWindow, IClipboard, IWindowSystem, IFileDialogs, ISystemMenu,
                 IUrlOpener>
getWindowComponent();

}  // namespace plum
