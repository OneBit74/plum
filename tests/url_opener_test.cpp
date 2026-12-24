// SPDX-License-Identifier: MPL-2.0
#include <gtest/gtest.h>

#include <string>

#include "plum/platform/url_opener.hpp"

namespace {

using plum::isOpenableUrl;

TEST(OpenableUrl, WebAndMailAddressesAre) {
  for (const char* url : {"https://example.com", "http://example.com/a?b=c&d=%20e#part", "HTTPS://Example.com",
                          "mailto:someone@example.com?subject=Hi"}) {
    EXPECT_TRUE(isOpenableUrl(url)) << url;
  }
}

TEST(OpenableUrl, WhatCouldRunOrOpenSomethingElseIsNot) {
  for (const char* url : {"", "example.com", "file:///etc/passwd", "javascript:alert(1)", "data:text/html,x", "ftp://example.com",
                          "/usr/bin/true", "C:\\Windows\\notepad.exe", "\\\\server\\share", "--help", "-https://example.com",
                          " https://example.com", "https", "https://", "mailto:", "httpsx://example.com"}) {
    EXPECT_FALSE(isOpenableUrl(url)) << url;
  }
}

TEST(OpenableUrl, SpacesQuotesControlAndOtherCharactersAreNot) {
  for (const char* rest : {"a b", "a\"b", "a'b", "a\nb", "a\tb", "a<b", "a>b", "a\\b", "a`b", "\xC3\xA4"}) {
    EXPECT_FALSE(isOpenableUrl("https://example.com/" + std::string{rest})) << rest;
  }
  EXPECT_FALSE(isOpenableUrl(std::string{"https://example.com/\0x", 22}));
  EXPECT_FALSE(isOpenableUrl("https://example.com/" + std::string(9000, 'a')));
}

}  // namespace
