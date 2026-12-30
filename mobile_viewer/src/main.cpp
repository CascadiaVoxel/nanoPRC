/* Copyright (C) 2023-2026 CascadiaVoxel LLC

    nanoPRC is free software: you can redistribute it and/or modify it under
    the terms of the GNU Affero General Public License as published by the
    Free Software Foundation, either version 3 of the License, or (at your
    option) any later version.

    nanoPRC is distributed in the hope that it will be useful, but WITHOUT
    ANY WARRANTY; without even the implied warranty of MERCHANTABILITY or
    FITNESS FOR A PARTICULAR PURPOSE. See the GNU Affero General Public
    License for more details.

    You should have received a copy of the GNU Affero General Public License
    along with nanoPRC. If not, see <https://www.gnu.org/licenses/>.
*/

#include <cstdio>
#include <cstdlib>
#include <cstddef>
#include <cinttypes>
#include <cstring>
#include <limits>
#include <cmath>
#include <iostream>
#include <string>
#include <vector>
#include <functional>
#include <mutex>
#include <cfloat>
#include <algorithm>

#include <prc_api.h>

#include <imgui.h>
#include <backends/imgui_impl_sdl3.h>
#include <backends/imgui_impl_opengl3.h>

#include "gles3_loader.h"
#include "scene.h"
#include "camera.h"
#include "product.h"
#include "mesh.h"
#include "skybox.h"
#include "shadow.h"
#include "composite.h"
#include "util.h"
#include "engine.h"

extern void releaseTextures();
static std::string g_loadErrorMessage;
static constexpr float kMoveSpeed = 4.0f;
static constexpr float kShiftMultiplier = 300.0f;
static constexpr float kTurnSpeed = 90.0f;

static const DirLight kDirLight = {
    Vector3(-0.174078f, -0.69311f, 0.696311f), // direction
    colorRGB(255, 255, 224),                   // color
    1.0f                                       // intensity
};

static constexpr PointLight kPointLight = {
    Vector3(14.0f, 7.0f, 3.0f), // position
    Vector3(1.0f, 1.0f, 1.0f),  // color
    0.0f                        // intensity
};

struct AtmosphereProperties
{
    float sunAltitude = 40.0f;
    float sunAzimuth = 0.0f;
    Vector3 sunColor = Vector3(1.0f, 1.0f, 1.0f);
    float sunIntensity = 1.0f;
    Vector3 skyColorHorizon = Vector3(56.0f / 255.0f);
    Vector3 skyColorZenith = Vector3(26.0f / 255.0f);
    float sunTightness = 500.0f;
};

static AtmosphereProperties g_atmosphere;
static Product *g_selectedProduct = nullptr;
static float g_renderScale = 1.0f;

static struct ActiveTouch {
    Uint64 id = 0;
    float x = 0.0f;
    float y = 0.0f;
    bool active = false;
} activeFingers[2];

static std::mutex g_fileDialogMutex;
static std::string g_pendingFileOpenPath;

static void SDLCALL OnFileDialogSelected(void *userdata, const char *const *filelist, int filter)
{
    std::lock_guard<std::mutex> lock(g_fileDialogMutex);
    if (!filelist)
    {
        g_loadErrorMessage = std::string("File dialog error: ") + SDL_GetError();
        return;
    }
    if (*filelist)
    {
        g_pendingFileOpenPath = *filelist;
    }
}

/* Drag and drop & Web API bridge for Emscripten */
static bool g_showUi = true;
static MobileEngineContext *g_engine = nullptr;
static SDL_Window *g_window = nullptr;
static bool *g_running = nullptr;
static std::vector<Product *> g_productIndex;

static Product *CollapseWrapperProduct(Product *prod)
{
    while (prod != nullptr && prod->numChildren() == 1)
    {
        Product *onlyChild = prod->children()[0];
        if (onlyChild != nullptr && onlyChild->isPartNode() && onlyChild->partNameSameAsProduct())
            prod = onlyChild;
        else
            break;
    }
    return prod;
}

static void IndexProductsPreOrder(Product *prod)
{
    prod = CollapseWrapperProduct(prod);
    if (prod == nullptr)
        return;

    g_productIndex.push_back(prod);
    for (uint32_t i = 0; i < prod->numChildren(); ++i)
        IndexProductsPreOrder(prod->children()[i]);
}

static void RebuildProductIndex(Scene &scene)
{
    g_productIndex.clear();
    if (scene.models() != nullptr && scene.mumProducts() > 0)
        IndexProductsPreOrder(&scene.models()[0]);
}

static void AppendJsonEscaped(std::string &out, const char *str)
{
    if (!str)
        return;
    for (const char *p = str; *p != '\0'; ++p)
    {
        unsigned char c = static_cast<unsigned char>(*p);
        switch (c)
        {
        case '\"': out += "\\\""; break;
        case '\\': out += "\\\\"; break;
        case '\b': out += "\\b"; break;
        case '\f': out += "\\f"; break;
        case '\n': out += "\\n"; break;
        case '\r': out += "\\r"; break;
        case '\t': out += "\\t"; break;
        default:
            if (c < 0x20)
            {
                char buf[8];
                std::snprintf(buf, sizeof(buf), "\\u%04x", (unsigned int)c);
                out += buf;
            }
            else
            {
                out.push_back(*p);
            }
            break;
        }
    }
}

static void SerializeProductJson(Product *prod, std::string &out)
{
    prod = CollapseWrapperProduct(prod);
    if (prod == nullptr)
    {
        out += "null";
        return;
    }

    int32_t nodeId = -1;
    for (size_t i = 0; i < g_productIndex.size(); ++i)
    {
        if (g_productIndex[i] == prod)
        {
            nodeId = static_cast<int32_t>(i);
            break;
        }
    }

    const char *label = prod->name() ? prod->name() : "";
    out += "{\"id\":";
    out += std::to_string(nodeId);
    out += ",\"name\":\"";
    AppendJsonEscaped(out, label);
    out += "\",\"visible\":";
    out += prod->enabled() ? "true" : "false";
    out += ",\"isPart\":";
    out += prod->isPartNode() ? "true" : "false";
    out += ",\"children\":[";

    bool first = true;
    for (uint32_t i = 0; i < prod->numChildren(); ++i)
    {
        Product *child = CollapseWrapperProduct(prod->children()[i]);
        if (child == nullptr)
            continue;
        if (!first)
            out += ",";
        first = false;
        SerializeProductJson(child, out);
    }
    out += "]}";
}

#if defined(__EMSCRIPTEN__)
#include <emscripten.h>
#define NANOPRC_WEB_API EMSCRIPTEN_KEEPALIVE
#else
#define NANOPRC_WEB_API
#endif

static std::string g_pendingWebDropPath;

extern "C" {

    NANOPRC_WEB_API
        void OnWebFileDropped(const char *virtualPath)
    {
        if (virtualPath && virtualPath[0] != '\0')
            g_pendingWebDropPath = virtualPath;
    }

    NANOPRC_WEB_API
        void NanoPRC_SetUiVisible(int visible)
    {
        g_showUi = (visible != 0);
    }

    NANOPRC_WEB_API
        int NanoPRC_GetUiVisible(void)
    {
        return g_showUi ? 1 : 0;
    }

    NANOPRC_WEB_API
        char *NanoPRC_GetModelTreeJson(void)
    {
        std::string json = "null";
        if (g_engine != nullptr &&
            g_engine->viewerScene.models() != nullptr &&
            g_engine->viewerScene.mumProducts() > 0)
        {
            if (g_productIndex.empty())
                RebuildProductIndex(g_engine->viewerScene);
            json.clear();
            SerializeProductJson(&g_engine->viewerScene.models()[0], json);
        }
        char *buf = static_cast<char *>(std::malloc(json.size() + 1));
        if (buf)
            std::memcpy(buf, json.c_str(), json.size() + 1);
        return buf;
    }

    NANOPRC_WEB_API
        int NanoPRC_SetNodeVisibility(int nodeId, int visible)
    {
        if (g_engine == nullptr || nodeId < 0 || static_cast<size_t>(nodeId) >= g_productIndex.size())
            return -1;

        Product *prod = g_productIndex[static_cast<size_t>(nodeId)];
        if (prod == nullptr)
            return -1;

        bool enable = (visible != 0);
        prod->setEnabled(enable);
        if (enable)
        {
            Product *parent = prod->parent();
            while (parent != nullptr)
            {
                parent->setEnabled(true);
                parent = parent->parent();
            }
        }
        return 0;
    }

    NANOPRC_WEB_API
        int NanoPRC_IsolateNode(int nodeId)
    {
        if (g_engine == nullptr ||
            g_engine->viewerScene.models() == nullptr ||
            g_engine->viewerScene.mumProducts() == 0)
            return -1;

        Product &root = g_engine->viewerScene.models()[0];

        if (nodeId < 0)
        {
            std::function<void(Product &)> enableAll = [&](Product &p) {
                p.setEnabled(true);
                for (uint32_t i = 0; i < p.numChildren(); ++i)
                    enableAll(*p.children()[i]);
                };
            enableAll(root);
            return 0;
        }

        if (static_cast<size_t>(nodeId) >= g_productIndex.size())
            return -1;

        Product *target = g_productIndex[static_cast<size_t>(nodeId)];
        if (target == nullptr)
            return -1;

        std::function<void(Product &, bool)> setAll = [&](Product &p, bool en) {
            p.setEnabled(en);
            for (uint32_t i = 0; i < p.numChildren(); ++i)
                setAll(*p.children()[i], en);
            };
        setAll(root, false);

        setAll(*target, true);
        Product *parent = target->parent();
        while (parent != nullptr)
        {
            parent->setEnabled(true);
            parent = parent->parent();
        }
        return 0;
    }

    NANOPRC_WEB_API
        char *NanoPRC_GetViewsJson(void)
    {
        std::string json = "[";
        if (g_engine != nullptr)
        {
            uint32_t numViews = g_engine->viewerCamera.getNumViews();
            for (uint32_t i = 0; i < numViews; ++i)
            {
                if (i > 0)
                    json += ",";
                const char *name = g_engine->viewerCamera.getViewName(i);
                json += "{\"index\":";
                json += std::to_string(i);
                json += ",\"name\":\"";
                AppendJsonEscaped(json, name ? name : "");
                json += "\"}";
            }
        }
        json += "]";
        char *buf = static_cast<char *>(std::malloc(json.size() + 1));
        if (buf)
            std::memcpy(buf, json.c_str(), json.size() + 1);
        return buf;
    }

    NANOPRC_WEB_API
        int NanoPRC_SetView(int viewIndex)
    {
        if (g_engine == nullptr || viewIndex < 0)
            return -1;

        uint32_t idx = static_cast<uint32_t>(viewIndex);
        if (idx >= g_engine->viewerCamera.getNumViews())
            return -1;

        g_engine->viewerCamera.setNewViewIndex(idx);
        return 0;
    }

    NANOPRC_WEB_API
        void NanoPRC_FitToView(void)
    {
        if (g_engine == nullptr ||
            g_engine->viewerScene.models() == nullptr ||
            g_engine->viewerScene.mumProducts() == 0)
            return;

        g_engine->viewerScene.models()[0].setModel(Matrix4(1.0f));
        g_engine->viewerScene.setCameraInitialPosition(&g_engine->viewerCamera);
        g_engine->viewerCamera.update();
    }

    NANOPRC_WEB_API
        void NanoPRC_SetOrthographic(int ortho)
    {
        if (g_engine == nullptr)
            return;

        bool isOrtho = (ortho != 0);
        g_engine->viewerCamera.isOrthographic() = isOrtho;
        if (isOrtho)
        {
            float dist = (g_engine->viewerCamera.position() - g_engine->viewerCamera.getCurrentOrbitCenter()).length();
            float currentScale = 1.0f;
            if (g_engine->viewerScene.models() != nullptr && g_engine->viewerScene.mumProducts() > 0)
            {
                const Matrix4 &m = g_engine->viewerScene.models()[0].model();
                currentScale = Vector3(m.columns[0].x, m.columns[0].y, m.columns[0].z).length();
                if (currentScale < 1e-5f)
                    currentScale = 1.0f;
            }
            g_engine->viewerCamera.setOrthoSize((dist * std::tan(mutil::radians(g_engine->viewerCamera.fov()) * 0.5f)) / currentScale);
        }
        g_engine->viewerCamera.update();
    }

    NANOPRC_WEB_API
        void NanoPRC_Dispose(void)
    {
        if (g_running != nullptr)
            *g_running = false;
    }

} // extern "C"

bool ResolveCrossPlatformAssetPath(const char *relativeAssetName, std::string &outAbsolutePath)
{
#if defined(SDL_PLATFORM_ANDROID)
    const char *internalWriteDir = SDL_GetPrefPath("com.cascadvoxel", "nanoprc_viewer");
    if (!internalWriteDir) return false;

    outAbsolutePath = std::string(internalWriteDir) + relativeAssetName;

    SDL_PathInfo fileInfo;
    if (SDL_GetPathInfo(outAbsolutePath.c_str(), &fileInfo)) {
        return true;
    }

    std::string assetResourcePath = std::string("assets/") + relativeAssetName;
    SDL_IOStream *assetIn = SDL_IOFromFile(assetResourcePath.c_str(), "rb");
    if (!assetIn) return false;

    SDL_IOStream *cacheOut = SDL_IOFromFile(outAbsolutePath.c_str(), "wb");
    if (!cacheOut) {
        SDL_CloseIO(assetIn);
        return false;
    }

    const size_t bufferSize = 4096;
    std::vector<uint8_t> buffer(bufferSize);
    size_t bytesRead = 0;
    while ((bytesRead = SDL_ReadIO(assetIn, buffer.data(), bufferSize)) > 0) {
        SDL_WriteIO(cacheOut, buffer.data(), bytesRead);
    }
    SDL_CloseIO(assetIn);
    SDL_CloseIO(cacheOut);
    return true;
#else
    outAbsolutePath = relativeAssetName;
    return true;
#endif
}

static float arc_projection(float x, float y)
{
    float r = 1.0f;
    float dist2 = x * x + y * y;
    float r2 = r * r;
    if (dist2 * 2.0f <= r2)
    {
        float z_arg = r2 - dist2;
        return sqrtf(z_arg < 0.0f ? 0.0f : z_arg);
    }
    return (r2 / 2.0f) / sqrtf(dist2);
}

static Matrix4 compute_rotation2(float x1, float y1, float z1, float x2, float y2, float z2)
{
    float lenSq1 = x1 * x1 + y1 * y1;
    Vector3 v0 = normalize(Vector3(x1, y1, lenSq1 <= 1.0f ? sqrtf(1.0f - lenSq1) : 0.0f));

    float lenSq2 = x2 * x2 + y2 * y2;
    Vector3 v1 = normalize(Vector3(x2, y2, lenSq2 <= 1.0f ? sqrtf(1.0f - lenSq2) : 0.0f));

    Vector3 axis = cross(v0, v1);
    float angle = acosf(clamp(dot(v0, v1), -1.0f, 1.0f));

    float c = cosf(angle);
    float s = sinf(angle);
    float t = 1.0f - c;
    float mag = sqrtf(axis.x * axis.x + axis.y * axis.y + axis.z * axis.z);

    if (mag > 0.0f)
    {
        axis.x /= mag;
        axis.y /= mag;
        axis.z /= mag;
    }
    else
    {
        axis = Vector3(0.0f, 0.0f, 1.0f);
    }

    float r00 = c + axis.x * axis.x * t;
    float r01 = axis.x * axis.y * t - axis.z * s;
    float r02 = axis.x * axis.z * t + axis.y * s;
    float r10 = axis.y * axis.x * t + axis.z * s;
    float r11 = c + axis.y * axis.y * t;
    float r12 = axis.y * axis.z * t - axis.x * s;
    float r20 = axis.z * axis.x * t - axis.y * s;
    float r21 = axis.z * axis.y * t + axis.x * s;
    float r22 = c + axis.z * axis.z * t;

    return Matrix4(r00, r01, r02, 0.0f,
        r10, r11, r12, 0.0f,
        r20, r21, r22, 0.0f,
        0.0f, 0.0f, 0.0f, 1.0f);
}

static void SetAllProductsEnabled(Product &prod, bool enabled)
{
    prod.setEnabled(enabled);
    for (uint32_t i = 0; i < prod.numChildren(); i++)
        SetAllProductsEnabled(*prod.children()[i], enabled);
}

static void EnableProductAndChildren(Product &prod)
{
    prod.setEnabled(true);
    for (uint32_t i = 0; i < prod.numChildren(); i++)
        EnableProductAndChildren(*prod.children()[i]);
}

static void EnableProductAndParents(Product &prod)
{
    prod.setEnabled(true);
    Product *parent = prod.parent();
    while (parent != nullptr)
    {
        parent->setEnabled(true);
        parent = parent->parent();
    }
}

static const char *ProductLabel(const Product &prod)
{
    return prod.name() ? prod.name() : "<unnamed product>";
}

static void DrawTree(Product &prod)
{
    if (prod.numChildren() == 1)
    {
        Product *onlyChild = prod.children()[0];
        if (onlyChild->isPartNode() && onlyChild->partNameSameAsProduct())
        {
            DrawTree(*onlyChild);
            return;
        }
    }

    ImGui::PushID(&prod);
    ImGuiTreeNodeFlags flag = 0;
    if (&prod == g_selectedProduct)
        flag |= ImGuiTreeNodeFlags_Selected;
    if (prod.numChildren() == 0)
        flag |= ImGuiTreeNodeFlags_Leaf;

    bool opened = ImGui::TreeNodeEx(ProductLabel(prod), flag);
    if (ImGui::IsItemClicked() && !ImGui::IsItemToggledOpen())
        g_selectedProduct = &prod;

    ImGui::SameLine(0, -2);
    ImGui::PushID(prod.enabledPtr());
    ImGui::Checkbox("", prod.enabledPtr());
    ImGui::PopID();

    if (ImGui::BeginPopupContextItem())
    {
        if (ImGui::MenuItem("Isolate Part"))
        {
            Product *root = &prod;
            while (root->parent() != nullptr)
                root = root->parent();
            SetAllProductsEnabled(*root, false);
            EnableProductAndChildren(prod);
            EnableProductAndParents(prod);
        }
        ImGui::EndPopup();
    }

    if (opened)
    {
        for (uint32_t k = 0; k < prod.numChildren(); k++)
            DrawTree(*prod.children()[k]);
        ImGui::TreePop();
    }
    ImGui::PopID();
}

static bool drawDebugMenu(SDL_Window *window, Scene &scene, Camera &camera, float deltaTime, int shadowRes, bool enableShadows)
{
    ImGui::Begin("Viewer Controls");

    if (ImGui::BeginTabBar("Tabs"))
    {
        if (ImGui::BeginTabItem("Main"))
        {
            if (ImGui::Button("Open File..."))
            {
                static const SDL_DialogFileFilter filters[] = {
                    { "3D PDF & PRC Files", "pdf;prc" },
                    { "All Files", "*" }
                };
                SDL_ShowOpenFileDialog(OnFileDialogSelected, nullptr, window, filters, SDL_arraysize(filters), nullptr, false);
            }
            ImGui::Separator();

            ImGui::Text("Framerate: %.1f fps", deltaTime > 0.0f ? (1.0f / deltaTime) : 0.0f);
            ImGui::Text("Resolution: %dx%d", scene.width(), scene.height());

            float oldScale = g_renderScale;
            ImGui::SliderFloat("Render Scale", &g_renderScale, 0.25f, 1.0f);
            if (oldScale != g_renderScale)
                scene.resize(scene.width(), scene.height(), g_renderScale, shadowRes, enableShadows);

          //  ImGui::Checkbox("Backface Culling", &scene.backfaceCull());
           // ImGui::Checkbox("Wireframe", &scene.wireframe());
            bool showExtraWire = scene.showExtraWireOverlays();
            if (ImGui::Checkbox("Extra Wire Overlays", &showExtraWire))
                scene.setShowExtraWireOverlays(showExtraWire);
         //   ImGui::SliderInt("Normal Debug Mode", &scene.normalDebugMode(), 0, 7);
            ImGui::EndTabItem();
        }

        if (ImGui::BeginTabItem("Lighting"))
        {
            ImGui::Checkbox("Fullbright", &scene.fullbright());
            if (ImGui::Button("Compute From File"))
            {
                scene.recommendLightingDefaults(&scene.ambientWeight(),
                    &scene.diffuseWeight(), &g_atmosphere.sunIntensity);
            }
            ImGui::SliderFloat("Ambient Weight", &scene.ambientWeight(), 0.0f, 2.5f, "%.3f");
            ImGui::SliderFloat("Diffuse Weight", &scene.diffuseWeight(), 0.0f, 2.5f, "%.3f");
            ImGui::SliderFloat("Camera Light", &scene.fillIntensity(), 0.0f, 3.0f, "%.3f");
            ImGui::SliderFloat("Sun Altitude", &g_atmosphere.sunAltitude, 0.0f, 360.0f);
            ImGui::SliderFloat("Sun Azimuth", &g_atmosphere.sunAzimuth, 0.0f, 360.0f);
            ImGui::SliderFloat("Sun Intensity", &g_atmosphere.sunIntensity, 0.0f, 10.0f);
            ImGui::ColorEdit3("Sun Color", g_atmosphere.sunColor.vec);
            ImGui::ColorEdit3("Horizon Color", g_atmosphere.skyColorHorizon.vec);
            ImGui::ColorEdit3("Zenith Color", g_atmosphere.skyColorZenith.vec);
            ImGui::EndTabItem();
        }

        if (ImGui::BeginTabItem("Objects"))
        {
            if (scene.models() != nullptr && scene.mumProducts() > 0)
            {
                if (ImGui::Button("Show All Parts"))
                    SetAllProductsEnabled(scene.models()[0], true);
                DrawTree(scene.models()[0]);
            }
            ImGui::EndTabItem();
        }

        if (ImGui::BeginTabItem("Views"))
        {
            uint32_t numViews = camera.getNumViews();
            bool isTransitioning = (camera.getCurrentViewIndex() != camera.getNewViewIndex());
            bool isOrtho = camera.isOrthographic();

            if (ImGui::Checkbox("Orthographic View", &isOrtho))
            {
                camera.isOrthographic() = isOrtho;
                if (isOrtho)
                {
                    float dist = (camera.position() - camera.getCurrentOrbitCenter()).length();
                    float currentScale = 1.0f;

                    if (scene.models() != nullptr && scene.mumProducts() > 0)
                    {
                        const Matrix4 &m = scene.models()[0].model();
                        currentScale = Vector3(m.columns[0].x, m.columns[0].y, m.columns[0].z).length();
                        if (currentScale < 1e-5f)
                            currentScale = 1.0f;
                    }

                    camera.setOrthoSize((dist * std::tan(mutil::radians(camera.fov()) * 0.5f)) / currentScale);
                }
                camera.update();
            }
            ImGui::Separator();
            if (numViews > 0)
            {
                for (uint32_t i = 0; i < numViews; i++)
                {
                    const char *name = camera.getViewName(i);
                    if (name)
                    {
                        int activeView = static_cast<int>(camera.getNewViewIndex());
                        if (ImGui::RadioButton(name, &activeView, i))
                        {
                            if (!isTransitioning && i != camera.getCurrentViewIndex())
                            {
                                camera.setNewViewIndex(i);
                            }
                        }
                    }
                }
            }
            ImGui::EndTabItem();
        }

        ImGui::EndTabBar();
    }

    ImVec2 mousePos = ImGui::GetMousePos();
    ImVec2 winPos = ImGui::GetWindowPos();
    ImVec2 winSize = ImGui::GetWindowSize();
    bool overWindow = (mousePos.x >= winPos.x && mousePos.x <= winPos.x + winSize.x &&
        mousePos.y >= winPos.y && mousePos.y <= winPos.y + winSize.y);
    bool mouseUsed = ImGui::IsMouseDown(ImGuiMouseButton_Left) && overWindow;
    ImGui::End();
    // Update Sun & Skybox each frame
    DirLight &sun = *scene.dirLight();
    Skybox *sky = scene.skybox();
    Quaternion q1 = mutil::rotateaxis(Vector3(0.0f, 1.0f, 0.0f), mutil::radians(g_atmosphere.sunAzimuth));
    Quaternion q2 = mutil::rotateaxis(Vector3(1.0f, 0.0f, 0.0f), mutil::radians(g_atmosphere.sunAltitude));
    sun.direction = mutil::rotatevector(q1 * q2, Vector3(0.0f, 0.0f, 1.0f));
    sun.color = g_atmosphere.sunColor;
    sun.intensity = g_atmosphere.sunIntensity;

    View *view = camera.getCurrentView();
    prc_api_view *api_view = (view != nullptr) ? &view->view_details : nullptr;

    if (api_view != nullptr && api_view->has_background_color)
    {
        Vector3 background_color = {
            (float)api_view->background_color[0],
            (float)api_view->background_color[1],
            (float)api_view->background_color[2]
        };
        sky->setHorizonColor(background_color);
        sky->setZenithColor(background_color);
    }
    else
    {
        sky->setHorizonColor(g_atmosphere.skyColorHorizon);
        sky->setZenithColor(g_atmosphere.skyColorZenith);
    }

    sky->setSunTightness(g_atmosphere.sunTightness);
    return mouseUsed;
}

static void LoadNewModelFile(
    const char *filePath,
    MobileEngineContext &engine,
    SDL_Window *window,
    int &w,
    int &h,
    int shadowResolution,
    bool enableShadows,
    int32_t &viewIndex,
    int32_t &targetViewIndex)
{
    // 1. Unload previous model and reset camera/UI state
    releaseTextures();
    g_productIndex.clear();
    engine.viewerScene.unload();
    engine.viewerCamera = Camera();
    g_selectedProduct = nullptr;
    viewIndex = -1;
    targetViewIndex = -1;
    g_loadErrorMessage.clear();

    // 2. Load the new file
    bool loaded = engine.viewerScene.load(filePath, &engine.viewerCamera, false, false);
    if (!loaded)
    {
        g_loadErrorMessage = "Could not load file: no valid 3D PRC data found.";
        return;
    }
    RebuildProductIndex(engine.viewerScene);

    // 3. Re-apply camera, lighting, post-processing, and FBO dimensions
    engine.viewerScene.setCameraInitialPosition(&engine.viewerCamera);
    engine.viewerScene.recommendLightingDefaults(
        &engine.viewerScene.ambientWeight(),
        &engine.viewerScene.diffuseWeight(),
        &g_atmosphere.sunIntensity);

    *engine.viewerScene.dirLight() = kDirLight;
    *engine.viewerScene.pointLight() = kPointLight;
    engine.viewerScene.enableBloom() = false;
    engine.viewerScene.enableToneMapping() = true;
    engine.viewerScene.compositor()->gamma() = 2.2f;
    engine.viewerScene.compositor()->exposure() = 1.0f;

    SDL_GetWindowSizeInPixels(window, &w, &h);
    engine.viewerCamera.setAspect((float)w / (float)h);
    engine.viewerCamera.update();
    if (!engine.viewerScene.resize(w, h, g_renderScale, shadowResolution, enableShadows))
    {
        g_loadErrorMessage = "Graphics framebuffer allocation failed.";
    }
}

int main(int argc, char *argv[])
{
    if (!SDL_Init(SDL_INIT_VIDEO | SDL_INIT_EVENTS))
    {
        std::cerr << "SDL initialization failed: " << SDL_GetError() << std::endl;
        return -1;
    }
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_PROFILE_MASK, SDL_GL_CONTEXT_PROFILE_ES);
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_MAJOR_VERSION, 3);
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_MINOR_VERSION, 0);
    SDL_Window *window = SDL_CreateWindow(
        "nanoPRC 3D PDF Viewer", 1024, 768,
        SDL_WINDOW_OPENGL | SDL_WINDOW_RESIZABLE
    );
    if (!window)
    {
        std::cerr << "Window creation failed: " << SDL_GetError() << std::endl;
        SDL_Quit();
        return -1;
    }
    SDL_GLContext glContext = SDL_GL_CreateContext(window);
    if (!glContext)
    {
        std::cerr << "GLES Context creation failed: " << SDL_GetError() << std::endl;
        SDL_DestroyWindow(window);
        SDL_Quit();
        return -1;
    }


/* In desktop OpenGL ES 3.0 (like ANGLE on Windows), extensions like EXT_color_buffer_float
  and EXT_color_buffer_half_float are active automatically if the GPU supports them.
  In WebGL 2.0, extensions remain disabled until gl.getExtension(...) is explicitly called!*/
#if defined(__EMSCRIPTEN__)
    EM_ASM({
        const gl = (typeof GL != 'undefined' && GL.currentContext) ? GL.currentContext.GLctx : null;
        if (gl) {
            gl.getExtension('EXT_color_buffer_float');
            gl.getExtension('EXT_color_buffer_half_float');
            gl.getExtension('OES_texture_float_linear');
            gl.getExtension('OES_texture_half_float_linear');
        }
        });
#endif


    SDL_GL_MakeCurrent(window, glContext);
    ResolveGLES3Extensions();
#if defined(SDL_PLATFORM_WIN32)
    if (!WinGLESGlobals<>::p_glGetUniformLocation || !WinGLESGlobals<>::p_glUniformMatrix4fv || !WinGLESGlobals<>::p_glEnable ||
        !WinGLESGlobals<>::p_glClear || !WinGLESGlobals<>::p_glClearColor || !WinGLESGlobals<>::p_glDrawElements)
    {
        SDL_LogCritical(SDL_LOG_CATEGORY_APPLICATION, "FATAL: Graphics driver failed to export core OpenGL ES functions.");
        SDL_DestroyWindow(window);
        SDL_Quit();
        return -1;
    }
#endif
    // Initialize ImGui for OpenGL ES 3.0 (#version 300 es)
    IMGUI_CHECKVERSION();
    ImGui::CreateContext();
    ImGui_ImplSDL3_InitForOpenGL(window, glContext);
    ImGui_ImplOpenGL3_Init("#version 300 es");
    MobileEngineContext engine;
    g_engine = &engine;
    g_window = window;

    const char *inputFile = (argc > 1) ? argv[1] : "triangle.pdf";
    if (!ResolveCrossPlatformAssetPath(inputFile, engine.activeResolvedPath))
    {
        std::cerr << "Failed to resolve asset path: " << inputFile << std::endl;
        return -1;
    }

    int w, h;
    int shadowResolution = 1024;
    bool enableShadows = false;
    SDL_GetWindowSizeInPixels(window, &w, &h);

    // 1. Load scene & initialize camera
    bool loaded = engine.viewerScene.load(engine.activeResolvedPath.c_str(), &engine.viewerCamera, false, false);
    if (!loaded)
    {
        g_loadErrorMessage = "Could not load initial file: no valid 3D PRC data found.";
    }
    else
    {
        RebuildProductIndex(engine.viewerScene);
        engine.viewerScene.setCameraInitialPosition(&engine.viewerCamera);

        // 2. Compute recommended lighting & initialize lights/skybox/postprocess
        engine.viewerScene.recommendLightingDefaults(
            &engine.viewerScene.ambientWeight(),
            &engine.viewerScene.diffuseWeight(),
            &g_atmosphere.sunIntensity);
        *engine.viewerScene.dirLight() = kDirLight;
        *engine.viewerScene.pointLight() = kPointLight;
        engine.viewerScene.enableBloom() = false;
        engine.viewerScene.enableToneMapping() = true;
        engine.viewerScene.compositor()->gamma() = 2.2f;
        engine.viewerScene.compositor()->exposure() = 1.0f;

        engine.viewerCamera.setAspect((float)w / (float)h);
        engine.viewerCamera.update();
        if (!engine.viewerScene.resize(w, h, g_renderScale, shadowResolution, enableShadows))
        {
            g_loadErrorMessage = "Graphics framebuffer allocation failed.";
        }
    }
    glEnable(GL_DEPTH_TEST);
    // Arcball state
    bool mouseDown = false;
    bool mouseMoved = false;
    bool dragStarted = false;
    int pressX = 0, pressY = 0;
    const int kClickSlopPixels = 4;
    int mouseUpX = 0, mouseUpY = 0;
    int mouseDownX = 0, mouseDownY = 0;
    bool mouseOverUI = false;
    float initialPinchDist = 0.0f;
    Matrix4 pinchStartMat = Matrix4(1.0f);
    Matrix4 currMat = Matrix4(1.0f);
    Matrix4 transToCenter = Matrix4(1.0f);
    Matrix4 transFromCenter = Matrix4(1.0f);
    Matrix4 cam2World = Matrix4(1.0f);
    Matrix4 world2Cam = Matrix4(1.0f);
    int32_t viewIndex = -1;
    int32_t target_view_index = -1;
    float time = SDL_GetTicks() / 1000.0f;
    bool running = true;
    g_running = &running;
    SDL_Event event;

    while (running)
    {

        /* Allow new files to be dropped into the webpage */
#if defined(__EMSCRIPTEN__)
        if (!g_pendingWebDropPath.empty())
        {
            std::string droppedPath = g_pendingWebDropPath;
            g_pendingWebDropPath.clear();

            LoadNewModelFile(
                droppedPath.c_str(),
                engine,
                window,
                w, h,
                shadowResolution,
                enableShadows,
                viewIndex,
                target_view_index
            );

            // Clean up temporary MEMFS file
            std::remove(droppedPath.c_str());
        }
#endif
        /* Load file selected from native file dialog */
        std::string selectedPath;
        {
            std::lock_guard<std::mutex> lock(g_fileDialogMutex);
            if (!g_pendingFileOpenPath.empty())
            {
                selectedPath = std::move(g_pendingFileOpenPath);
                g_pendingFileOpenPath.clear();
            }
        }
        if (!selectedPath.empty())
        {
            engine.activeResolvedPath = std::move(selectedPath);
            LoadNewModelFile(
                engine.activeResolvedPath.c_str(),
                engine,
                window,
                w, h,
                shadowResolution,
                enableShadows,
                viewIndex,
                target_view_index
            );
        }

        float lastTime = time;
        time = SDL_GetTicks() / 1000.0f;
        float deltaTime = time - lastTime;
        float wheelDelta = 0.0f;
        while (SDL_PollEvent(&event))
        {
            ImGui_ImplSDL3_ProcessEvent(&event);
            if (event.type == SDL_EVENT_QUIT)
            {
                running = false;
            }
            else if (event.type == SDL_EVENT_DROP_FILE)
            {
                if (event.drop.data && event.drop.data[0] != '\0')
                {
                    engine.activeResolvedPath = event.drop.data;
                    LoadNewModelFile(
                        engine.activeResolvedPath.c_str(),
                        engine,
                        window,
                        w, h,
                        shadowResolution,
                        enableShadows,
                        viewIndex,
                        target_view_index
                    );
                }
            }
            else if (event.type == SDL_EVENT_WINDOW_RESIZED)
            {
                SDL_GetWindowSizeInPixels(window, &w, &h);
                if (w > 0 && h > 0)
                {
                    engine.viewerCamera.setAspect((float)w / (float)h);
                    engine.viewerScene.resize(w, h, g_renderScale, shadowResolution, enableShadows);
                }
            }
            else if (event.type == SDL_EVENT_FINGER_DOWN && !ImGui::GetIO().WantCaptureMouse)
            {
                for (int i = 0; i < 2; ++i)
                {
                    if (!activeFingers[i].active)
                    {
                        activeFingers[i] = { event.tfinger.fingerID, event.tfinger.x * w, event.tfinger.y * h, true };
                        break;
                    }
                }
                if (activeFingers[0].active && activeFingers[1].active)
                {
                    mouseDown = false;
                    dragStarted = false;
                    mouseMoved = false;
                    float dx = activeFingers[1].x - activeFingers[0].x;
                    float dy = activeFingers[1].y - activeFingers[0].y;
                    initialPinchDist = sqrtf(dx * dx + dy * dy);
                    if (engine.viewerScene.models() != nullptr && engine.viewerScene.mumProducts() > 0)
                        pinchStartMat = engine.viewerScene.models()[0].model();
                }
            }
            else if (event.type == SDL_EVENT_FINGER_UP)
            {
                for (int i = 0; i < 2; ++i)
                {
                    if (activeFingers[i].active && activeFingers[i].id == event.tfinger.fingerID)
                        activeFingers[i].active = false;
                }
                initialPinchDist = 0.0f;
                dragStarted = false;
                for (int i = 0; i < 2; ++i)
                {
                    if (activeFingers[i].active)
                    {
                        pressX = mouseUpX = mouseDownX = (int)activeFingers[i].x;
                        pressY = mouseUpY = mouseDownY = (int)activeFingers[i].y;
                        if (engine.viewerScene.models() != nullptr && engine.viewerScene.mumProducts() > 0)
                            currMat = engine.viewerScene.models()[0].model();
                    }
                }
            }
            else if (event.type == SDL_EVENT_FINGER_MOTION && !ImGui::GetIO().WantCaptureMouse)
            {
                for (int i = 0; i < 2; ++i)
                {
                    if (activeFingers[i].active && activeFingers[i].id == event.tfinger.fingerID)
                    {
                        activeFingers[i].x = event.tfinger.x * w;
                        activeFingers[i].y = event.tfinger.y * h;
                    }
                }
                if (activeFingers[0].active && activeFingers[1].active && initialPinchDist > 1.0f &&
                    engine.viewerScene.models() != nullptr && engine.viewerScene.mumProducts() > 0)
                {
                    float dx = activeFingers[1].x - activeFingers[0].x;
                    float dy = activeFingers[1].y - activeFingers[0].y;
                    float currDist = sqrtf(dx * dx + dy * dy);
                    float scaleFactor = clamp(currDist / initialPinchDist, 0.1f, 10.0f);
                    Matrix4 scaleMat = mutil::scale(Matrix4(1.0f), Vector3(scaleFactor, scaleFactor, scaleFactor));
                    engine.viewerScene.models()[0].setModel(transFromCenter * scaleMat * transToCenter * pinchStartMat);
                }
            }
            else if (event.type == SDL_EVENT_MOUSE_MOTION && !(activeFingers[0].active && activeFingers[1].active))
            {
                mouseMoved = true;
                mouseDownX = (int)event.motion.x;
                mouseDownY = (int)event.motion.y;
                if (mouseDown)
                {
                    if (!dragStarted &&
                        std::abs(mouseDownX - pressX) + std::abs(mouseDownY - pressY) > kClickSlopPixels)
                    {
                        dragStarted = true;
                    }
                }
                else
                {
                    mouseUpX = mouseDownX;
                    mouseUpY = mouseDownY;
                }
            }
            else if (event.type == SDL_EVENT_MOUSE_BUTTON_DOWN && event.button.button == SDL_BUTTON_LEFT &&
                !(activeFingers[0].active && activeFingers[1].active))
            {
                if (!ImGui::GetIO().WantCaptureMouse)
                {
                    if (engine.viewerScene.models() != nullptr && engine.viewerScene.mumProducts() > 0)
                        currMat = engine.viewerScene.models()[0].model();
                    mouseDown = true;
                    dragStarted = false;
                    pressX = (int)event.button.x;
                    pressY = (int)event.button.y;
                    mouseUpX = mouseDownX = pressX;
                    mouseUpY = mouseDownY = pressY;
                }
            }
            else if (event.type == SDL_EVENT_MOUSE_BUTTON_UP && event.button.button == SDL_BUTTON_LEFT)
            {
                mouseDown = false;
                dragStarted = false;
            }
            else if (event.type == SDL_EVENT_MOUSE_WHEEL && !ImGui::GetIO().WantCaptureMouse)
            {
                if (engine.viewerScene.models() != nullptr && engine.viewerScene.mumProducts() > 0)
                    currMat = engine.viewerScene.models()[0].model();
                wheelDelta = event.wheel.y;
            }
        }
        // Arcball rotation & wheel zoom on root product
        if (((mouseDown && dragStarted && mouseMoved) || wheelDelta != 0.0f) &&
            !(activeFingers[0].active && activeFingers[1].active) &&
            engine.viewerScene.models() != nullptr && engine.viewerScene.mumProducts() > 0)

        {
            Matrix4 mat;
            if (wheelDelta == 0.0f)
            {
                int minDim = std::min(w, h) - 1;
                if (minDim > 0)
                {
                    float px = (1.0f / (float)minDim) * (2.0f * mouseUpX - w - 1);
                    float py = (1.0f / (float)minDim) * (2.0f * mouseUpY - h - 1);
                    float qx = (1.0f / (float)minDim) * (2.0f * mouseDownX - w - 1);
                    float qy = (1.0f / (float)minDim) * (2.0f * mouseDownY - h - 1);
                    Matrix4 matRot = compute_rotation2(px, py, arc_projection(px, py),
                        qx, qy, arc_projection(qx, qy));
                    Matrix4 matRotWorld = cam2World * matRot * world2Cam;
                    mat = transFromCenter * matRotWorld * transToCenter * currMat;
                    engine.viewerScene.models()[0].setModel(mat);
                }
            }
            else
            {
                float scaleFactor = 1.0f + wheelDelta * 0.1f;
                Matrix4 scaleMat = mutil::scale(Matrix4(1.0f), Vector3(scaleFactor, scaleFactor, scaleFactor));
                // Scale around the orbit center so the model never drifts off the trackball pivot!
                engine.viewerScene.models()[0].setModel(transFromCenter * scaleMat * transToCenter * currMat);
            }
            mouseMoved = false;
        }
        // Clear default back buffer before scene + ImGui pass
        glBindFramebuffer(GL_FRAMEBUFFER, 0);
        glViewport(0, 0, w, h);
        glClearColor(0.0f, 0.0f, 0.0f, 1.0f);
        glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
        ImGui_ImplOpenGL3_NewFrame();
        ImGui_ImplSDL3_NewFrame();
        ImGui::NewFrame();
        // Render 3D scene
        if (engine.viewerScene.models() != nullptr && engine.viewerScene.mumProducts() > 0)
        {
            glEnable(GL_DEPTH_TEST);
            engine.viewerScene.render(&engine.viewerCamera);
        }
        // Render ImGui overlay on top
        glDisable(GL_DEPTH_TEST);
        glViewport(0, 0, w, h);
        if (g_showUi)
        {
            mouseOverUI = drawDebugMenu(window, engine.viewerScene, engine.viewerCamera, deltaTime, shadowResolution, enableShadows);
        }
        else
        {
            mouseOverUI = false;
            DirLight &sun = *engine.viewerScene.dirLight();
            Skybox *sky = engine.viewerScene.skybox();
            Quaternion q1 = mutil::rotateaxis(Vector3(0.0f, 1.0f, 0.0f), mutil::radians(g_atmosphere.sunAzimuth));
            Quaternion q2 = mutil::rotateaxis(Vector3(1.0f, 0.0f, 0.0f), mutil::radians(g_atmosphere.sunAltitude));
            sun.direction = mutil::rotatevector(q1 * q2, Vector3(0.0f, 0.0f, 1.0f));
            sun.color = g_atmosphere.sunColor;
            sun.intensity = g_atmosphere.sunIntensity;
            sky->setHorizonColor(g_atmosphere.skyColorHorizon);
            sky->setZenithColor(g_atmosphere.skyColorZenith);
            sky->setSunTightness(g_atmosphere.sunTightness);
        }

        /* Run target_view_index check AFTER drawDebugMenu (which calls setNewViewIndex)
           and BEFORE upDateView (which consumes _hasTransitionTarget on step 0) */
        if (engine.viewerScene.models() != nullptr && engine.viewerScene.mumProducts() > 0 &&
            target_view_index != (int32_t)engine.viewerCamera.getNewViewIndex())
        {
            target_view_index = (int32_t)engine.viewerCamera.getNewViewIndex();
            bool isImmediate = (target_view_index == (int32_t)engine.viewerCamera.getCurrentViewIndex());

            double targetZCenter = engine.viewerCamera.getViewCenterOrbitZ(target_view_index);
            Matrix4 targetCam2World = engine.viewerCamera.getViewCameraMatrix(target_view_index);
            Vector3 viewCamPos(
                targetCam2World.columns[3].x,
                targetCam2World.columns[3].y,
                targetCam2World.columns[3].z
            );
            Vector4 targetWorldCenter = targetCam2World * Vector4(0.0f, 0.0f, (float)targetZCenter, 1.0f);

            Matrix4 targetRotOnly = targetCam2World;
            targetRotOnly.columns[3] = Vector4(0.0f, 0.0f, 0.0f, 1.0f);
            Matrix4 targetWorld2Cam = mutil::transpose(targetRotOnly);

            Vector3 bMin = engine.viewerScene.bboxMin();
            Vector3 bMax = engine.viewerScene.bboxMax();
            bool hasValidBounds = std::isfinite(bMin.x) && std::isfinite(bMax.x) && (bMax.x >= bMin.x);
            float modelDiag = hasValidBounds ? (bMax - bMin).length() : 100.0f;
            if (!std::isfinite(modelDiag) || modelDiag <= 1e-4f)
                modelDiag = 100.0f;

            Vector3 modelCenter = hasValidBounds
                ? (bMin + bMax) * 0.5f
                : Vector3(targetWorldCenter.x, targetWorldCenter.y, targetWorldCenter.z);
            float camDist = std::max((viewCamPos - modelCenter).length(), fabsf((float)targetZCenter));
            float requiredFar = camDist + modelDiag * 2.0f;

            printf("[ViewTransition] %d -> %d | diag=%.2f camDist=%.2f targetZ=%.2f startOrtho=%.2f\n",
                (int)engine.viewerCamera.getCurrentViewIndex(), target_view_index,
                modelDiag, camDist, targetZCenter, engine.viewerCamera.orthoSize());


            if (engine.viewerCamera.hasPDFProjection(target_view_index))
            {
                prc_api_projection pdf_view_projection = engine.viewerCamera.getPDFProjection(target_view_index);
                float far_clip = engine.viewerCamera.far();
                float near_clip = engine.viewerCamera.near();
                float scale_factor = 1.0f;

                if (pdf_view_projection.clip_style == PRC_API_PROJ_CLIP_XNF)
                {
                    near_clip = (float)pdf_view_projection.near_clip_dist;
                    if (pdf_view_projection.has_far_clip_dist)
                        far_clip = (float)pdf_view_projection.far_clip_dist;
                    else
                        far_clip = std::max(requiredFar * 2.0f, 1000.0f);
                }
                else if (pdf_view_projection.clip_style == PRC_API_PROJ_CLIP_ANF)
                {
                    near_clip = std::max(0.1f, std::min(modelDiag * 0.01f, std::max(0.1f, camDist - modelDiag)));
                    far_clip = std::max(modelDiag * 10.0f, std::max(requiredFar * 2.0f, near_clip * 100.0f));
                }

                if (near_clip <= 0.0f)
                    near_clip = (pdf_view_projection.projection_type == PRC_API_PROJ_PERSPECTIVE) ? 0.01f : 0.0f;
                if (far_clip <= near_clip)
                    far_clip = near_clip + std::max(requiredFar * 2.0f, 1000.0f);

                float aspect = (engine.viewerCamera.aspect() > 1e-5f) ? engine.viewerCamera.aspect() : 1.0f;

                float halfW = modelDiag * 0.5f;
                float halfH = modelDiag * 0.5f;
                if (hasValidBounds)
                {
                    Vector3 viewMin(FLT_MAX, FLT_MAX, FLT_MAX);
                    Vector3 viewMax(-FLT_MAX, -FLT_MAX, -FLT_MAX);
                    for (int c = 0; c < 8; ++c)
                    {
                        Vector4 corner(
                            (c & 1) ? bMax.x : bMin.x,
                            (c & 2) ? bMax.y : bMin.y,
                            (c & 4) ? bMax.z : bMin.z,
                            1.0f
                        );
                        Vector4 vc = targetWorld2Cam * corner;
                        viewMin.x = std::min(viewMin.x, vc.x);
                        viewMin.y = std::min(viewMin.y, vc.y);
                        viewMax.x = std::max(viewMax.x, vc.x);
                        viewMax.y = std::max(viewMax.y, vc.y);
                    }
                    halfW = std::max(0.001f, (viewMax.x - viewMin.x) * 0.5f);
                    halfH = std::max(0.001f, (viewMax.y - viewMin.y) * 0.5f);
                }

                if (pdf_view_projection.projection_type == PRC_API_PROJ_ORTHO)
                {
                    if (pdf_view_projection.has_ortho_scale)
                    {
                        scale_factor = (float)pdf_view_projection.ortho_scale;
                        if (scale_factor <= 0.0f)
                            scale_factor = 1.0f;
                    }

                    float fit_half_height = std::max(halfH, halfW / aspect);
                    if (fit_half_height <= 1e-4f)
                        fit_half_height = camDist * std::tan(mutil::radians(45.0f) * 0.5f);

                    constexpr float kDefaultAnnotHalfHeightPt = 261.0f;
                    float min_ortho = modelDiag * 0.02f;
                    float max_ortho = std::max(fit_half_height * 1.15f, modelDiag * 0.6f);
                    if (max_ortho < min_ortho)
                        max_ortho = min_ortho;

                    float ortho_half_height = clamp(kDefaultAnnotHalfHeightPt / scale_factor, min_ortho, max_ortho);

                    if (pdf_view_projection.has_overall_binding)
                    {
                        switch (pdf_view_projection.overall_binding)
                        {
                        case PRC_API_PROJ_SCALE_ABSOLUTE:
                            ortho_half_height = clamp(kDefaultAnnotHalfHeightPt / scale_factor, min_ortho, max_ortho);
                            break;
                        case PRC_API_PROJ_SCALE_W:
                            ortho_half_height = (halfW / aspect) / scale_factor;
                            break;
                        case PRC_API_PROJ_SCALE_H:
                            ortho_half_height = halfH / scale_factor;
                            break;
                        case PRC_API_PROJ_SCALE_MIN:
                            ortho_half_height = std::max(halfH, halfW / aspect) / scale_factor;
                            break;
                        case PRC_API_PROJ_SCALE_MAX:
                            ortho_half_height = std::min(halfH, halfW / aspect) / scale_factor;
                            break;
                        default:
                            break;
                        }
                    }

                    if (isImmediate)
                    {
                        engine.viewerCamera.isOrthographic() = true;
                        engine.viewerCamera.setNear(near_clip);
                        engine.viewerCamera.setFar(far_clip);
                        engine.viewerCamera.setTargetOrthoSize(ortho_half_height);
                        engine.viewerCamera.setOrthoSize(ortho_half_height);
                        engine.viewerCamera.update();
                    }
                    else
                    {
                        engine.viewerCamera.setTransitionTarget(true, ortho_half_height, engine.viewerCamera.fov(), near_clip, far_clip);
                    }
                }
                else if (pdf_view_projection.projection_type == PRC_API_PROJ_PERSPECTIVE)
                {
                    float fov = pdf_view_projection.has_fov ? (float)pdf_view_projection.fov : engine.viewerCamera.fov();
                    fov = clamp(fov, 1.0f, 179.0f);

                    if (pdf_view_projection.has_perspec_scale)
                    {
                        if (pdf_view_projection.ps_type == PRC_API_TYPE_DOUBLE)
                        {
                            float ps_diameter = (float)pdf_view_projection.perspec_scale.dble_val;
                            if (ps_diameter > 0.0f && near_clip > 0.0f)
                            {
                                float fov_rad = 2.0f * std::atan((ps_diameter * 0.5f) / near_clip);
                                fov = clamp(mutil::degrees(fov_rad), 1.0f, 179.0f);
                            }
                        }
                        else
                        {
                            float half_tan = std::tan(mutil::radians(fov) * 0.5f);
                            switch (pdf_view_projection.perspec_scale.enum_val)
                            {
                            case PRC_API_PROJ_SCALE_W:
                                half_tan /= aspect;
                                break;
                            case PRC_API_PROJ_SCALE_H:
                                break;
                            case PRC_API_PROJ_SCALE_MIN:
                                half_tan /= std::min(1.0f, aspect);
                                break;
                            case PRC_API_PROJ_SCALE_MAX:
                                half_tan /= std::max(1.0f, aspect);
                                break;
                            default:
                                break;
                            }
                            fov = clamp(mutil::degrees(2.0f * std::atan(half_tan)), 1.0f, 179.0f);
                        }
                    }

                    if (isImmediate)
                    {
                        engine.viewerCamera.isOrthographic() = false;
                        engine.viewerCamera.clearExplicitOrthoSize();
                        engine.viewerCamera.setNear(near_clip);
                        engine.viewerCamera.setFar(far_clip);
                        engine.viewerCamera.setFov(fov);
                        engine.viewerCamera.update();
                    }
                    else
                    {
                        float fallbackOrtho = camDist * std::tan(mutil::radians(fov) * 0.5f);
                        engine.viewerCamera.setTransitionTarget(false, fallbackOrtho, fov, near_clip, far_clip);
                    }
                }
            }
            else
            {
                engine.viewerCamera.clearExplicitOrthoSize();
                float fallbackNear = std::max(0.1f, std::min(modelDiag * 0.01f, std::max(0.1f, camDist - modelDiag)));
                float fallbackFar = std::max({ modelDiag * 10.0f, requiredFar * 2.0f, fallbackNear * 100.0f });
                float fallbackFov = 45.0f;
                float fallbackOrtho = camDist * std::tan(mutil::radians(fallbackFov) * 0.5f);

                if (isImmediate)
                {
                    engine.viewerCamera.isOrthographic() = false;
                    engine.viewerCamera.setNear(fallbackNear);
                    engine.viewerCamera.setFar(fallbackFar);
                    engine.viewerCamera.setFov(fallbackFov);
                    engine.viewerCamera.update();
                }
                else
                {
                    engine.viewerCamera.setTransitionTarget(false, fallbackOrtho, fallbackFov, fallbackNear, fallbackFar);
                }
            }

            /* Lets also check if there are any cross sections defined in the view */
            if (engine.viewerCamera.hasPDFCrossSections(target_view_index))
            {
                /* We can have multiple cross sections */
                const std::vector<prc_api_cross_section> &cross_sections = engine.viewerCamera.getPDFCrossSections(target_view_index);
                engine.viewerScene.setCrossSections(cross_sections);
            }
            else
            {
                engine.viewerScene.clearCrossSections();
            }

            /* Apply the PDF NA settings for the target view */
            engine.viewerScene.applyViewNodeOverrides(target_view_index);
#if 0
            Vector4 tWorldCenter = targetCam2World * Vector4(0.0f, 0.0f, (float)targetZCenter, 1.0f);
            Vector4 modelInView = mutil::inverse(targetCam2World) * Vector4(modelCenter.x, modelCenter.y, modelCenter.z, 1.0f);
            printf("[ViewDiag] view=%d camPos=(%.1f,%.1f,%.1f) fwd=(%.2f,%.2f,%.2f) modelCenter=(%.1f,%.1f,%.1f) modelInView=(%.1f,%.1f,%.1f) rootEnabled=%d\n",
                target_view_index,
                viewCamPos.x, viewCamPos.y, viewCamPos.z,
                targetCam2World.columns[2].x, targetCam2World.columns[2].y, targetCam2World.columns[2].z,
                modelCenter.x, modelCenter.y, modelCenter.z,
                modelInView.x, modelInView.y, modelInView.z,
                engine.viewerScene.models()[0].enabled() ? 1 : 0);
#endif
        }

        /* 2. Update arcball pivot matrices when the active view index settles */
        if (viewIndex != (int32_t)engine.viewerCamera.getCurrentViewIndex())
        {
            double camZCenter = engine.viewerCamera.getCurrentViewCenterOrbitZ();
            cam2World = engine.viewerCamera.getCurrentViewCameraMatrix();
            Vector4 offset_vector = Vector4(0.0, 0.0, camZCenter, 1.0);
            Vector4 modelWorldCenter = cam2World * offset_vector;
            viewIndex = (int32_t)engine.viewerCamera.getCurrentViewIndex();
            transToCenter = Matrix4(1.0f);
            transFromCenter = Matrix4(1.0f);
            transToCenter = mutil::translate(transToCenter,
                Vector3(-modelWorldCenter.x, -modelWorldCenter.y, -modelWorldCenter.z));
            transFromCenter = mutil::translate(transFromCenter,
                Vector3(modelWorldCenter.x, modelWorldCenter.y, modelWorldCenter.z));
            cam2World.columns[3] = Vector4(0.0, 0.0, 0.0, 1.0);
            world2Cam = mutil::transpose(cam2World);
        }

        if (!g_loadErrorMessage.empty())
        {
            mouseOverUI = true;
            ImGui::SetNextWindowPos(ImVec2(w * 0.5f, h * 0.5f), ImGuiCond_Always, ImVec2(0.5f, 0.5f));
            if (ImGui::Begin("Load Error", nullptr, ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoCollapse))
            {
                ImGui::TextColored(ImVec4(1.0f, 0.4f, 0.4f, 1.0f), "%s", g_loadErrorMessage.c_str());
                if (ImGui::Button("OK"))
                {
                    g_loadErrorMessage.clear();
                }
            }
            ImGui::End();
        }

        if (engine.viewerScene.models() != nullptr && engine.viewerScene.mumProducts() > 0)
            engine.viewerCamera.upDateView(engine.viewerScene.models()[0]);
        ImGui::Render();
        ImGui_ImplOpenGL3_RenderDrawData(ImGui::GetDrawData());
        SDL_GL_SwapWindow(window);
    }

    g_running = nullptr;
    g_engine = nullptr;
    g_window = nullptr;
    g_productIndex.clear();

    ImGui_ImplOpenGL3_Shutdown();
    ImGui_ImplSDL3_Shutdown();
    ImGui::DestroyContext();
    engine.viewerScene.unload();
    SDL_GL_DestroyContext(glContext);
    SDL_DestroyWindow(window);
    SDL_Quit();
    return 0;
}