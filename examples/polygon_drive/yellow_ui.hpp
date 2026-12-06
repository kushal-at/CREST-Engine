#pragma once

#include "beam_vehicle.hpp"
#include "open_world.hpp"

#include "matrix/renderer2d/renderer2d.hpp"
#include "matrix/ui/ui_font.hpp"

#include <string>
#include <vector>

namespace PolygonDrive {

enum class GameScreen : std::uint8_t {
    SplashLoading = 0,
    TitleMenu = 1,
    Garage = 2,
    Options = 3,
    Playing = 4,
    Paused = 5,
};

struct UiSettings {
    int selectedCarIdx = 0;
    bool manualTransmission = false;
    int cameraMode = 0; // 0 = Chase, 1 = Close Chase, 2 = Hood, 3 = Orbit
    float masterVolume = 0.82f;
    float cameraFovDeg = 68.0f;
    bool showControlsBar = true;
};

struct UiAction {
    bool startDrive = false;
    bool quitGame = false;
    bool carChanged = false;
    bool resetCar = false;
    bool repairCar = false;
};

class YellowUI {
public:
    void initialize(Matrix::Renderer2D& renderer);
    void shutdown(Matrix::Renderer2D& renderer);

    void renderSplash(Matrix::Renderer2D& renderer,
                      float width,
                      float height,
                      float progress,
                      const std::string& statusText);

    UiAction updateAndRender(Matrix::Renderer2D& renderer,
                             GameScreen& screen,
                             UiSettings& settings,
                             const std::vector<BeamVehicleSpec>& catalog,
                             const VehicleTelemetry& telemetry,
                             const OpenWorld& world,
                             float width,
                             float height,
                             float mouseX,
                             float mouseY,
                             bool mouseDown,
                             bool mouseJustPressed,
                             float fps);

private:
    bool drawYellowPillButton(Matrix::Renderer2D& renderer,
                              Matrix::RectF rect,
                              const std::string& label,
                              bool selected,
                              float mouseX,
                              float mouseY,
                              bool mouseDown,
                              bool mouseJustPressed);

    void drawYellowCard(Matrix::Renderer2D& renderer,
                        Matrix::RectF rect,
                        float radius,
                        Matrix::Color fill,
                        Matrix::Color border,
                        float borderThickness = 2.5f);

    void drawHud(Matrix::Renderer2D& renderer,
                 const UiSettings& settings,
                 const std::vector<BeamVehicleSpec>& catalog,
                 const VehicleTelemetry& telemetry,
                 const OpenWorld& world,
                 float width,
                 float height,
                 float fps);

    Matrix::UI::UIFontSet fonts_{};
    Matrix::Texture2D texCrestLogo_{};
    Matrix::Texture2D texTitleWordmark_{};
    bool initialized_ = false;
};

} // namespace PolygonDrive
