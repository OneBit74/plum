#pragma once

#include <fruit/fruit.h>

#include "engine/assets/image_cache.hpp"

namespace engine::testing_support {

// An ImageCache wired to a (mock) renderer, the same way the composition root wires it.
inline fruit::Component<IImageCache> getTestImageCacheComponent(IRenderer* renderer,
                                                                AssetConfig* config) {
  return fruit::createComponent()
      .bindInstance(*renderer)
      .bindInstance(*config)
      .install(getImageCacheComponent);
}

}  // namespace engine::testing_support
