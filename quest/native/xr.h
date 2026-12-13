#pragma once
#include <android_native_app_glue.h>
#include <string>

namespace quest {
struct Controls {
    float steer{}, vertical{}, gas{}, brake{}, grip{}, leftGrip{}, gears{};
    bool a{}, b{}, x{}, y{}, menu{}, keyboard{}, rightClick{};
};
void input(Controls controls);
void releaseInput();
void startGame(android_app* app);
const std::string& status();
void stopGame();
void run(android_app* app);
} // namespace quest
