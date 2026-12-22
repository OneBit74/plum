// SPDX-License-Identifier: MPL-2.0
#pragma once

#include <fruit/fruit.h>

#include "plum/assets/image_cache.hpp"

namespace plum::testing_support {

// An ImageCache wired to a (mock) renderer, the same way the composition root wires it.
inline fruit::Component<IImageCache> getTestImageCacheComponent(IRenderer* renderer,
                                                                AssetConfig* config) {
  return fruit::createComponent()
      .bindInstance(*renderer)
      .bindInstance(*config)
      .install(getImageCacheComponent);
}

}  // namespace plum::testing_support
