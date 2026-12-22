// SPDX-License-Identifier: MPL-2.0
// X11: GLFW's own input context hands over what input methods commit, without showing the
// text while it is composed.
#include "text_input.hpp"

namespace plum::detail {

void prepareTextInput() {}
void connectTextInput(GLFWwindow* /*window*/, std::vector<InputEvent>* /*events*/) {}
void disconnectTextInput(GLFWwindow* /*window*/) {}
void setTextInput(GLFWwindow* /*window*/, const std::optional<TextInputArea>& /*area*/) {}
void cancelComposition(GLFWwindow* /*window*/) {}

}  // namespace plum::detail
