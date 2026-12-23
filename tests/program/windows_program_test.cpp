// SPDX-License-Identifier: MPL-2.0
// Starts windows_program.exe (next to this program) the ways people do: with its output
// redirected, from a terminal, and with only one of the two outputs redirected.
#if defined(_WIN32)
#include <cstdio>
#include <cstring>
#include <fstream>
#include <iterator>
#include <string>
#include <vector>

#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>

#include <gtest/gtest.h>

#include "plum/assets/program_directory.hpp"

namespace {

const std::filesystem::path kProgram = plum::programDirectory() / "windows_program.exe";

// Runs the program and gives its exit code. Null handles: none passed on, as from a terminal.
DWORD run(HANDLE out, HANDLE err) {
  STARTUPINFOW startup{};
  startup.cb = sizeof startup;
  const bool redirected = out != nullptr || err != nullptr;
  if (redirected) {
    startup.dwFlags = STARTF_USESTDHANDLES;
    startup.hStdOutput = out;
    startup.hStdError = err;
  }
  PROCESS_INFORMATION process{};
  std::wstring command = L"\"" + kProgram.wstring() + L"\"";
  if (CreateProcessW(nullptr, command.data(), nullptr, nullptr, redirected ? TRUE : FALSE, 0, nullptr, nullptr, &startup,
                     &process) == FALSE) {
    return GetLastError();
  }
  WaitForSingleObject(process.hProcess, INFINITE);
  DWORD code = 0;
  GetExitCodeProcess(process.hProcess, &code);
  CloseHandle(process.hThread);
  CloseHandle(process.hProcess);
  return code;
}

HANDLE inheritableFile(const std::filesystem::path& path) {
  SECURITY_ATTRIBUTES inherit{.nLength = sizeof inherit, .lpSecurityDescriptor = nullptr, .bInheritHandle = TRUE};
  return CreateFileW(path.c_str(), GENERIC_WRITE, FILE_SHARE_READ, &inherit, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
}

std::string content(const std::filesystem::path& path) {
  std::ifstream file{path};
  return {std::istreambuf_iterator<char>{file}, {}};
}

// A console of this program's own, whose text can be read back.
class Console {
 public:
  Console() {
    FreeConsole();
    AllocConsole();
    screen_ = CreateFileW(L"CONOUT$", GENERIC_READ | GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr,
                          OPEN_EXISTING, 0, nullptr);
  }
  ~Console() {
    CloseHandle(screen_);
    FreeConsole();
  }
  Console(const Console&) = delete;
  Console& operator=(const Console&) = delete;

  [[nodiscard]] bool valid() const { return screen_ != INVALID_HANDLE_VALUE; }
  [[nodiscard]] std::string text() const {
    std::vector<char> characters(80 * 25);
    DWORD read = 0;
    ReadConsoleOutputCharacterA(screen_, characters.data(), static_cast<DWORD>(characters.size()), {0, 0}, &read);
    return {characters.data(), read};
  }

 private:
  HANDLE screen_{INVALID_HANDLE_VALUE};
};

class WindowsProgram : public ::testing::Test {
 protected:
  void TearDown() override {
    std::error_code error;
    std::filesystem::remove(out_, error);
    std::filesystem::remove(err_, error);
  }
  std::filesystem::path out_{std::filesystem::path{::testing::TempDir()} / "plum_program_out.txt"};
  std::filesystem::path err_{std::filesystem::path{::testing::TempDir()} / "plum_program_err.txt"};
};

TEST_F(WindowsProgram, HasNoConsoleOfItsOwn) {
  std::ifstream file{kProgram, std::ios::binary};
  const std::vector<char> bytes{std::istreambuf_iterator<char>{file}, {}};
  ASSERT_GT(bytes.size(), sizeof(IMAGE_DOS_HEADER));
  IMAGE_DOS_HEADER dos{};
  std::memcpy(&dos, bytes.data(), sizeof dos);
  IMAGE_NT_HEADERS64 header{};
  ASSERT_GT(bytes.size(), static_cast<std::size_t>(dos.e_lfanew) + sizeof header);
  std::memcpy(&header, bytes.data() + dos.e_lfanew, sizeof header);
  EXPECT_EQ(header.OptionalHeader.Subsystem, IMAGE_SUBSYSTEM_WINDOWS_GUI);
}

TEST_F(WindowsProgram, ManifestAndIconAndRedirectedOutput) {
  HANDLE out = inheritableFile(out_);
  HANDLE err = inheritableFile(err_);
  EXPECT_EQ(run(out, err), 0U);
  CloseHandle(out);
  CloseHandle(err);
  EXPECT_EQ(content(out_),
            "code page 65001\nfile opened\ndpi per monitor v2\nicon 16: 16\nicon 32: 32\nicon 48: 48\nicon 256: 256\n");
  EXPECT_EQ(content(err_), "an error\n");
}

TEST_F(WindowsProgram, PrintsInTheTerminalThatStartedIt) {
  const Console console;
  if (!console.valid()) {
    GTEST_SKIP() << "no console here";
  }
  EXPECT_EQ(run(nullptr, nullptr), 0U);
  const std::string text = console.text();
  EXPECT_NE(text.find("code page 65001"), std::string::npos) << text;
  EXPECT_NE(text.find("an error"), std::string::npos) << text;
}

TEST_F(WindowsProgram, OneRedirectedOutputStaysAndTheOtherGoesToTheTerminal) {
  const Console console;
  if (!console.valid()) {
    GTEST_SKIP() << "no console here";
  }
  HANDLE out = inheritableFile(out_);
  EXPECT_EQ(run(out, nullptr), 0U);
  CloseHandle(out);
  EXPECT_NE(content(out_).find("code page 65001"), std::string::npos);
  const std::string text = console.text();
  EXPECT_EQ(text.find("code page 65001"), std::string::npos) << text;
  EXPECT_NE(text.find("an error"), std::string::npos) << text;
}

}  // namespace
#endif
