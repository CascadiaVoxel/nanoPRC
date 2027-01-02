/* Copyright (C) 2023-2027 CascadiaVoxel LLC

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

#ifndef _SCENE_H_
#define _SCENE_H_

#include <cstdint>
#include <vector>
#include "text.h"
#include "shader.h"
#include "prc_api.h"

class Camera;
class Mesh;
class Model;
class MeshShader;
class Skybox;
class SkyboxShader;
class ShadowShader;
class ShadowMap;
class Compositor;
class CompositeShader;
class Bloom;
class Product;
class Graphics2D;

class Scene
{
public:
    void render(Camera *camera);
    void setCameraInitialPosition(Camera *camera);
    void recommendLightingWeights(float *ambientWeight, float *diffuseWeight) const;
    void recommendLightingDefaults(float *ambientWeight, float *diffuseWeight,
        float *sunIntensity) const;

    void applyViewNodeOverrides(int viewIndex);
    void load(const char *infile, Camera *camera, bool memoryLeakCheck = false, bool exactGeomOnly = false);
    void unload();

    void setCrossSections(const std::vector<prc_api_cross_section> &crossSections);
    void clearCrossSections();
    const std::vector<prc_api_cross_section> &crossSections() const { return _crossSections; }

    constexpr Graphics2D *getTextRenderPtr() { return _textRenderer; }

    constexpr Product *models() { return _products; }
    constexpr const Product *models() const { return _products; }
    constexpr uint32_t mumProducts() const { return _nproducts; }

    constexpr Skybox *skybox() { return _skybox; }
    constexpr const Skybox *skybox() const { return _skybox; }

    /** When false (the default), a view's embedded background color, if present, wins over
        the manually set atmosphere colors below each frame in renderModels(). When true, the
        manual atmosphere colors are left alone instead. */
    constexpr bool &overrideEmbeddedBackground() { return _overrideEmbeddedBackground; }

    /** Whether the camera's current view carries an embedded background color to override. */
    bool embeddedBackgroundAvailable(Camera *camera) const;

    constexpr bool &wireframe() { return _wireframe; }
    /** Solid surfaces with their triangle edges drawn over them. Only the edges of surfaces that can be seen are
        drawn: the lines are depth tested against the solid pass, which is drawn a little behind where it is. Ignored
        while wireframe() is on. */
    constexpr bool &wireOverlay() { return _wireOverlay; }
    constexpr Vector3 &wireOverlayColor() { return _wireOverlayColor; }

    constexpr Mesh *ground() { return _groundPlane; }
    constexpr bool &enableGround() { return _enableGround; }
    constexpr float &groundHeight() { return _groundHeight; }
    constexpr Vector2 &groundSize() { return _groundSize; }

    constexpr bool &fullbright() { return _fullbright; }
    constexpr bool &backfaceCull() { return _backfaceCull; }
    constexpr float &ambientWeight() { return _ambientWeight; }
    constexpr float ambientWeight() const { return _ambientWeight; }
    /** How strongly the light that follows the camera shines; 0 is off. */
    constexpr float &fillIntensity() { return _fillIntensity; }
    constexpr float fillIntensity() const { return _fillIntensity; }
    constexpr float &diffuseWeight() { return _diffuseWeight; }
    constexpr float diffuseWeight() const { return _diffuseWeight; }
    constexpr int &normalDebugMode() { return _normalDebugMode; }
    constexpr int normalDebugMode() const { return _normalDebugMode; }

    constexpr DirLight *dirLight() { return &_dirLight; }
    constexpr const DirLight *dirLight() const { return &_dirLight; }

    constexpr PointLight *pointLight() { return &_pointLight; }
    constexpr const PointLight *pointLight() const { return &_pointLight; }

    constexpr ShadowMap *shadowMap() { return _shadowMap; }
    constexpr const ShadowMap *shadowMap() const { return _shadowMap; }

    constexpr Compositor *compositor() { return _compositor; }
    constexpr const Compositor *compositor() const { return _compositor; }

    constexpr bool &enableBloom() { return _enableBloom; }
    constexpr Bloom *bloom() { return _bloom; }
    constexpr const Bloom *bloom() const { return _bloom; }

    constexpr bool &enableToneMapping() { return _enableToneMapping; }

    constexpr bool &enableMotion() { return _enableMotion; }

    void setShowExtraWireOverlays(bool enabled);
    constexpr bool showExtraWireOverlays() const { return _showExtraWireOverlays; }

    constexpr int width() const { return _width; }
    constexpr int height() const { return _height; }

    constexpr int renderWidth() const { return _renderWidth; }
    constexpr int renderHeight() const { return _renderHeight; }

    Vector3 bboxMin() const { return Vector3((float)_bbox_min[0], (float)_bbox_min[1], (float)_bbox_min[2]); }
    Vector3 bboxMax() const { return Vector3((float)_bbox_max[0], (float)_bbox_max[1], (float)_bbox_max[2]); }

    void resize(
        int width, int height, float renderScale,
        int shadowResolution, bool enableShadows);

    /* The framebuffer the finished frame is drawn into: 0, the window's
       own, unless batch mode gives an offscreen one to read the frame from */
    void setOutputFramebuffer(unsigned int framebuffer) { _outputFramebuffer = framebuffer; }

    Scene();
    ~Scene();

private:

    struct ViewNodeOverride
    {
        Product *product;
        bool visible;
        bool hasOpacity;
        float opacity;
        bool hasTransform;
        Matrix4 transform;
    };
    std::vector<std::vector<ViewNodeOverride>> _viewNodeOverrides;

    //Model *_models;
    //uint32_t _nModels;

    Product *_products;
    uint32_t _nproducts;

    std::vector<prc_api_cross_section> _crossSections;
    void renderCrossSectionPlanes(Camera *camera) const;

    MeshShader *_meshShader;

    Graphics2D *_textRenderer;

    SkyboxShader *_skyboxShader;
    Skybox *_skybox;
    bool _overrideEmbeddedBackground;

    bool _wireframe;
    bool _wireOverlay;
    Vector3 _wireOverlayColor;
    bool _backfaceCull;

    /* Ground */
    Mesh *_groundPlane;
    bool _enableGround;
    float _groundHeight;
    Vector2 _groundSize;
    Matrix4 _groundModel;

    /* Lighting */
    bool _fullbright;
    float _ambientWeight;
    float _diffuseWeight;
    float _fillIntensity;
    int _normalDebugMode;

    DirLight _dirLight;
    PointLight _pointLight;

    ShadowShader *_shadowShader;
    ShadowMap *_shadowMap;

    CompositeShader *_compositeShader;
    Compositor *_compositor;

    bool _enableBloom;
    Bloom *_bloom;

    bool _enableToneMapping;

    bool _enableMotion;

    bool _showExtraWireOverlays;

    int _width, _height;
    int _renderWidth, _renderHeight;
    unsigned int _outputFramebuffer;

    double _bbox_min[3];
    double _bbox_max[3];

    /* wireOverlay: draw only the triangle edges of the surfaces, for the lines of solid + wireframe */
    void renderModels(Camera *camera, bool wireOverlay = false) const;
    void renderWireOverlay(Camera *camera) const;
    void renderSkybox(Camera *camera) const;

    void renderLightmap() const;

    void convertTree(prc_context *ctx, prc_api_data data, prc_api_product *api_product,
        Product *app_product, Product *heap, uint32_t *product_count,
        Vector4 *minBound, Vector4 *maxBound, uint8_t *font_atlas_created,
        const Matrix4 &parentMatrix = Matrix4(1.0f), uint8_t parentIdentity = 1, unsigned depth = 0);

    void addRepItems(prc_context *ctx, prc_api_data data, prc_api_part *api_part,
        Product *app_product, Product *heap, uint32_t *product_count,
        Vector4 *minBound, Vector4 *maxBound, uint8_t is_identity, Matrix4 matrix,
        const prc_pdf_node_path &ownerProductPath);
};

#endif // _SCENE_H_
