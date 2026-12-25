---
hide:
  - navigation
  - toc
---

# psyqo

A C++20 library for writing PlayStation programs: the GPU and its ordering tables, controllers, memory cards, the CD-ROM drive, sound, fixed point math and the GTE, coroutines and a task queue.

- [Getting started](getting-started.md): the toolchain, a first program, and running it.
- [Concepts](concepts.md): applications and scenes, fragments, memory, and what costs time on the console.
- [Reference](reference/index.md): every header, by subject.
- [Examples](https://github.com/pcsx-redux/nugget/tree/main/psyqo/examples): one small program per subject, each with its source.
- [Learn the PlayStation](https://learn.consoledev.net/): a book that explains the machine from the start, with psyqo.

```c++
#include "psyqo/application.hh"
#include "psyqo/gpu.hh"
#include "psyqo/scene.hh"

namespace {

class Hello final : public psyqo::Application {
    void prepare() override {
        psyqo::GPU::Configuration config;
        config.set(psyqo::GPU::Resolution::W320)
            .set(psyqo::GPU::VideoMode::AUTO)
            .set(psyqo::GPU::ColorMode::C15BITS)
            .set(psyqo::GPU::Interlace::PROGRESSIVE);
        gpu().initialize(config);
    }
    void createScene() override;
};

class MainScene final : public psyqo::Scene {
    // Once per frame: a background that goes from black to blue.
    void frame() override {
        uint8_t blue = gpu().getFrameCount();
        gpu().clear({{0, 0, blue}});
    }
};

Hello app;
MainScene mainScene;

void Hello::createScene() { pushScene(&mainScene); }

}  // namespace

int main() { return app.run(); }
```

The same repository, [nugget](https://github.com/pcsx-redux/nugget), also holds [OpenBIOS](https://github.com/pcsx-redux/nugget/tree/main/openbios), a free replacement for the console's BIOS, and the music players. [Getting started](getting-started.md) says how to add it to a project.
