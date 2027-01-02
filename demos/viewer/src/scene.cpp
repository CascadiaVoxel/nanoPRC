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

#include "scene.h"

#include <cfloat>
#include <cstdio>
#include <cstdlib>
#include <string>

#include <prc_api.h>
#include "text.h"
#include "camera.h"
#include "product.h"
#include "skybox.h"
#include "graphics2d.h"
#include "mesh.h"
#include "shadow.h"
#include "composite.h"
#include "bloom.h"
#include <cfloat>
#include <cmath>

#define SHADOW_MAP_TEXTURE_UNIT 8
#define COMPOSITE_TEXTURE_UNIT 9

/* How strongly the light that follows the camera shines by default (see Lighting.fill_intensity). Set so a
   0.69 grey face looking at the camera draws at about 185 of 255 with the sun on, as Adobe Acrobat draws it
   (measured on a ball bearing model: Acrobat 184 to 192, here 176 to 192 at 2.5 with the ambient turned down). */
static const float kDefaultFillIntensity = 2.5f;

/* Where the camera's light shines, the ambient light is turned down to this fraction of the weight set, so
   a colour with no blue in it (a pure yellow, say) is not lifted toward white by an ambient colour of white
   that the file gives: with it Acrobat's yellow (208, 208, 64) is matched within 8 at a fill of 2.5. The
   fraction is reached at a fill of kDefaultFillIntensity, and is reached gradually below it. */
static const float kAmbientWithFill = 0.55f;

static const Vertex kPlaneVertices[] = {
    Vertex{
        Vector3{-0.5f, 0.0f, -0.5f},
        Vector3{0.0f, 1.0f, 0.0f},
        Vector3{1.0f, 1.0f, 1.0f},
        Vector2{0.0f, 0.0f}},
    Vertex{
        Vector3{0.5f, 0.0f, -0.5f},
        Vector3{0.0f, 1.0f, 0.0f},
        Vector3{1.0f, 1.0f, 1.0f},
        Vector2{1.0f, 0.0f}},
    Vertex{
        Vector3{0.5f, 0.0f, 0.5f},
        Vector3{0.0f, 1.0f, 0.0f},
        Vector3{1.0f, 1.0f, 1.0f},
        Vector2{1.0f, 1.0f}},
    Vertex{
        Vector3{-0.5f, 0.0f, 0.5f},
        Vector3{0.0f, 1.0f, 0.0f},
        Vector3{1.0f, 1.0f, 1.0f},
        Vector2{1.0f, 0.0f}}};

static const GLuint kPlaneIndices[] = {
    0, 2, 1,
    0, 3, 2};

struct WorldClipPlane
{
    Vector4 plane;             // (nx, ny, nz, -dot(n, p0))
    Vector3 pointOnPlane;
    Vector3 normal;
    Vector3 planeColor;
    float opacity;
    bool visible;
    Vector3 intersectionColor;
};

static std::vector<WorldClipPlane> buildWorldClipPlanes(
    const std::vector<prc_api_cross_section> &sections,
    const Matrix4 &rootLocalToWorld, float planeBias)
{
    std::vector<WorldClipPlane> out;
    size_t count = std::min<size_t>(sections.size(), 6);
    out.reserve(count);

    // Normal matrix (inverse-transpose of upper 3x3) for transforming plane normals
    Matrix4 invTranspose = mutil::transpose(mutil::inverse(rootLocalToWorld));

    for (size_t i = 0; i < count; ++i)
    {
        const prc_api_cross_section &cs = sections[i];

        // ISO 32000-1 Table 313 (/O): the null entry identifies the unrotated normal axis,
        // and the normal points into the removed half-space (so negate for gl_ClipDistance >= 0)
        Vector3 baseNormal(-1.0f, 0.0f, 0.0f);
        if (cs.orientation_null_mask & 1)
            baseNormal = Vector3(-1.0f, 0.0f, 0.0f); // [null, ry, rz] -> YZ plane
        else if (cs.orientation_null_mask & 2)
            baseNormal = Vector3(0.0f, -1.0f, 0.0f); // [rx, null, rz] -> XZ plane
        else if (cs.orientation_null_mask & 4)
            baseNormal = Vector3(0.0f, 0.0f, -1.0f); // [rx, ry, null] -> XY plane

        Quaternion rot;
        if (!(cs.orientation_null_mask & 1))
            rot = rot * mutil::rotateaxis(Vector3(1.0f, 0.0f, 0.0f), mutil::radians((float)cs.orientation_of_cutting_plane[0]));
        if (!(cs.orientation_null_mask & 2))
            rot = rot * mutil::rotateaxis(Vector3(0.0f, 1.0f, 0.0f), mutil::radians((float)cs.orientation_of_cutting_plane[1]));
        if (!(cs.orientation_null_mask & 4))
            rot = rot * mutil::rotateaxis(Vector3(0.0f, 0.0f, 1.0f), mutil::radians((float)cs.orientation_of_cutting_plane[2]));

        Vector3 localN = mutil::rotatevector(rot, baseNormal);
        Vector4 localN4(localN.x, localN.y, localN.z, 0.0f);

        Vector4 localP4(
            (float)cs.center_of_rotation[0],
            (float)cs.center_of_rotation[1],
            (float)cs.center_of_rotation[2],
            1.0f);

        Vector4 worldP4 = rootLocalToWorld * localP4;
        Vector4 worldN4 = invTranspose * localN4;
        Vector3 worldP(worldP4.x, worldP4.y, worldP4.z);
        Vector3 worldN = normalize(Vector3(worldN4.x, worldN4.y, worldN4.z));

        WorldClipPlane wcp;
        wcp.pointOnPlane = worldP;
        wcp.normal = worldN;
        // Shift slightly along +worldN so coplanar geometry stays on the kept side (d > 0)
        wcp.plane = Vector4(worldN.x, worldN.y, worldN.z, -dot(worldN, worldP) + planeBias);
        wcp.planeColor = Vector3((float)cs.plane_color[0], (float)cs.plane_color[1], (float)cs.plane_color[2]);
        wcp.opacity = clamp((float)cs.opacity, 0.0f, 1.0f);
        wcp.visible = (cs.visibility != 0);
        wcp.intersectionColor = Vector3(
            (float)cs.intersection_color[0],
            (float)cs.intersection_color[1],
            (float)cs.intersection_color[2]);
        out.push_back(wcp);
    }
    return out;
}

static void setCompanionVisibilityRecursive(Product *product, bool enabled)
{
    if (product == NULL)
        return;

    Product *companion = product->renderCompanion();
    if (companion)
        companion->setEnabled(enabled);

    for (uint32_t i = 0; i < product->numChildren(); i++)
    {
        setCompanionVisibilityRecursive(product->children()[i], enabled);
    }
}

void Scene::setCrossSections(const std::vector<prc_api_cross_section> &crossSections)
{
    _crossSections = crossSections;
}

void Scene::clearCrossSections()
{
    _crossSections.clear();
}

void Scene::setCameraInitialPosition(Camera *camera)
{
    const float kFallbackDiagonal = 100.0f;
    const float kFallbackNear = 0.1f;
    const float kFallbackFar = 1000.0f;

    bool bboxFinite =
        std::isfinite(_bbox_min[0]) && std::isfinite(_bbox_min[1]) && std::isfinite(_bbox_min[2]) &&
        std::isfinite(_bbox_max[0]) && std::isfinite(_bbox_max[1]) && std::isfinite(_bbox_max[2]);
    bool bboxOrdered =
        (_bbox_max[0] >= _bbox_min[0]) &&
        (_bbox_max[1] >= _bbox_min[1]) &&
        (_bbox_max[2] >= _bbox_min[2]);
    bool bboxValid = bboxFinite && bboxOrdered;

    if (!bboxValid)
    {
        printf("Warning: invalid scene bounding box (min=[%g,%g,%g], max=[%g,%g,%g]); using camera fallback values.\n",
            _bbox_min[0], _bbox_min[1], _bbox_min[2],
            _bbox_max[0], _bbox_max[1], _bbox_max[2]);
    }

    Vector3 center = Vector3(0.0f, 0.0f, 0.0f);
    float diagonal = kFallbackDiagonal;

    if (bboxValid)
    {
        Vector3 max = Vector3(_bbox_max[0], _bbox_max[1], _bbox_max[2]);
        Vector3 min = Vector3(_bbox_min[0], _bbox_min[1], _bbox_min[2]);
        center = Vector3((_bbox_max[0] + _bbox_min[0]) * 0.5f,
            (_bbox_max[1] + _bbox_min[1]) * 0.5f,
            (_bbox_max[2] + _bbox_min[2]) * 0.5f);

        diagonal = (max - min).length();
        if (!std::isfinite(diagonal) || diagonal <= 1e-4f)
        {
            diagonal = kFallbackDiagonal;
        }
    }

    if (camera->getNumViews() > 0)
    {
        camera->setView(0);
    }
    else
    {
        /* Set the camera 1.5 times its diagonal length away from the center */
        Vector3 direction = Vector3(0.0f, 0.0f, 1.0f);
        Vector3 position = center + direction * diagonal * 1.5f;
        camera->setPosition(position);
    }

    camera->setFov(45.0f);

    // Near plane: 1% of diagonal (or minimum fallback near)
    float nearPlane = std::max(kFallbackNear, diagonal * 0.01f);

    // Far plane: 10x diagonal, but always keep a healthy ratio to near.
    float farPlane = std::max(diagonal * 10.0f, nearPlane * 100.0f);

    if (!std::isfinite(nearPlane) || !std::isfinite(farPlane) || farPlane <= nearPlane)
    {
        printf("Warning: invalid camera clip planes computed (near=%g, far=%g); using defaults.\n",
            nearPlane, farPlane);
        nearPlane = kFallbackNear;
        farPlane = kFallbackFar;
    }

    //printf("BBox diagonal=%.2f, near=%.2f, far=%.2f, ratio=%.1f:1\n",
    //    diagonal, nearPlane, farPlane, farPlane / nearPlane);

    camera->setNear(nearPlane);
    camera->setFar(farPlane);
}

void Scene::recommendLightingDefaults(float *ambientWeight, float *diffuseWeight,
    float *sunIntensity) const
{
    const float defaultAmbient = 0.6f;
    const float defaultDiffuse = 1.0f;
    const float defaultSunIntensity = 1.0f;

    double sumDiffuseLuma = 0.0;
    double sumDiffuseSaturation = 0.0;
    double sumSpecularLuma = 0.0;
    uint32_t count = 0;

    if (_products != NULL)
    {
        for (uint32_t i = 0; i < _nproducts; i++)
        {
            const Product &product = _products[i];
            const Material *materials = product.materials();
            uint32_t numMaterials = product.numMaterials();

            if (materials == NULL || numMaterials == 0)
                continue;

            for (uint32_t m = 0; m < numMaterials; m++)
            {
                const Vector3 &d = materials[m].diffuse;
                const Vector3 &s = materials[m].specular;

                float dMax = fmaxf(d.x, fmaxf(d.y, d.z));
                float dMin = fminf(d.x, fminf(d.y, d.z));
                float dSat = (dMax > 1e-5f) ? ((dMax - dMin) / dMax) : 0.0f;

                float dLuma = 0.2126f * d.x + 0.7152f * d.y + 0.0722f * d.z;
                float sLuma = 0.2126f * s.x + 0.7152f * s.y + 0.0722f * s.z;

                sumDiffuseLuma += dLuma;
                sumDiffuseSaturation += dSat;
                sumSpecularLuma += sLuma;
                count++;
            }
        }
    }

    if (count == 0)
    {
        if (ambientWeight)
            *ambientWeight = defaultAmbient;
        if (diffuseWeight)
            *diffuseWeight = defaultDiffuse;
        if (sunIntensity)
            *sunIntensity = defaultSunIntensity;
        return;
    }

    {
        float avgDiffuseLuma = (float)(sumDiffuseLuma / count);
        float avgDiffuseSat = (float)(sumDiffuseSaturation / count);
        float avgSpecularLuma = (float)(sumSpecularLuma / count);

        float ambient = 0.72f
            - 0.20f * avgDiffuseLuma
            - 0.12f * avgDiffuseSat
            + 0.08f * (1.0f - avgSpecularLuma);

        float diffuse = 0.95f
            + 0.18f * avgDiffuseSat
            + 0.10f * (1.0f - avgDiffuseLuma)
            - 0.06f * avgSpecularLuma;

        float sun = 0.95f
            + 0.30f * (1.0f - avgDiffuseLuma)
            - 0.18f * avgSpecularLuma;

        if (ambientWeight)
            *ambientWeight = clamp(ambient, 0.25f, 0.90f);
        if (diffuseWeight)
            *diffuseWeight = clamp(diffuse, 0.80f, 1.35f);
        if (sunIntensity)
            *sunIntensity = clamp(sun, 0.45f, 1.35f);
    }
}

void Scene::recommendLightingWeights(float *ambientWeight, float *diffuseWeight) const
{
    recommendLightingDefaults(ambientWeight, diffuseWeight, NULL);
}

void Scene::setShowExtraWireOverlays(bool enabled)
{
    _showExtraWireOverlays = enabled;

    if (_products != NULL && _nproducts > 0)
    {
        setCompanionVisibilityRecursive(&_products[0], enabled);
    }
}

void Scene::render(Camera *camera)
{
    glViewport(0, 0, _renderWidth, _renderHeight);

    camera->update();

    if (_enableGround && 0)
    {
        _groundModel = Matrix4(1.0f);
        _groundModel = mutil::scale(_groundModel, Vector3(_groundSize.x, 1.0f, _groundSize.y));
        _groundModel = mutil::translate(_groundModel, Vector3(0.0f, _groundHeight, 0.0f));
    }

    View *view = camera->getCurrentView();
    prc_api_view *api_view = (view != nullptr) ? &view->view_details : nullptr;

    if (!_overrideEmbeddedBackground && api_view != nullptr && api_view->has_background_color)
    {
        Vector3 background_color = {
            (float)api_view->background_color[0],
            (float)api_view->background_color[1],
            (float)api_view->background_color[2]
        };
        _skybox->setHorizonColor(background_color);
        _skybox->setZenithColor(background_color);
    }

    //glDisable(GL_DEPTH_TEST);
    glDepthFunc(GL_LESS);
    glDepthMask(GL_TRUE);
    glDisable(GL_CULL_FACE);

#ifdef __APPLE__
    /* Fallback path for stricter macOS drivers: render directly to default FBO. */
    glBindFramebuffer(GL_FRAMEBUFFER, _outputFramebuffer);
    glViewport(0, 0, _width, _height);
    glClearColor(0.0f, 0.0f, 0.0f, 1.0f);
    glClear(GL_DEPTH_BUFFER_BIT | GL_COLOR_BUFFER_BIT);

    if (_wireframe)
        glPolygonMode(GL_FRONT_AND_BACK, GL_LINE);
    else
        glPolygonMode(GL_FRONT_AND_BACK, GL_FILL);

    /* The sky first, writing no depth: geometry then draws over it, and
       transparent geometry (which writes no depth either) blends with it.
       Drawn after, the sky covered every pixel still at the far plane,
       transparent geometry included. */
    if (!_wireframe)
    {
        glDepthMask(GL_FALSE);
        glDepthFunc(GL_LEQUAL);
        renderSkybox(camera);
        glDepthFunc(GL_LESS);
        glDepthMask(GL_TRUE);
    }

    if (_backfaceCull)
        glEnable(GL_CULL_FACE);
    else
        glDisable(GL_CULL_FACE);

    renderModels(camera);

    /* Solid + wireframe: the lines go over the solid surfaces (culling stays as set, so the edges of a culled
       back face are left out too) */
    if (_wireOverlay && !_wireframe)
        renderWireOverlay(camera);

    glDisable(GL_CULL_FACE);

    glPolygonMode(GL_FRONT_AND_BACK, GL_FILL);
    return;
#endif

    /* glClear honours the depth mask */
    glDepthMask(GL_TRUE);

    /* Shadow mapping */
    if (!_wireframe && _shadowMap)
    {
        _shadowMap->bind();
        glViewport(0, 0, _shadowMap->resolution(), _shadowMap->resolution());

        glClear(GL_DEPTH_BUFFER_BIT);

        renderLightmap();
    }

    /* Standard rendering */
    // glEnable(GL_CULL_FACE);
    _compositor->use();
    glViewport(0, 0, _compositor->width(), _compositor->height());

    glClearColor(0.0f, 0.0f, 0.0f, 1.0f);
    glClear(GL_DEPTH_BUFFER_BIT | GL_COLOR_BUFFER_BIT);

    if (_wireframe)
        glPolygonMode(GL_FRONT_AND_BACK, GL_LINE);
    else
        glPolygonMode(GL_FRONT_AND_BACK, GL_FILL);

    /* The sky first, writing no depth: geometry then draws over it, and
       transparent geometry (which writes no depth either) blends with it.
       Drawn after, the sky covered every pixel still at the far plane,
       transparent geometry included. */
    if (!_wireframe)
    {
        glDepthMask(GL_FALSE);
        glDepthFunc(GL_LEQUAL);
        renderSkybox(camera);
        glDepthFunc(GL_LESS);
        glDepthMask(GL_TRUE);
    }

    if (_backfaceCull)
        glEnable(GL_CULL_FACE);
    else
        glDisable(GL_CULL_FACE);

    renderModels(camera);

    /* Solid + wireframe: the lines go over the solid surfaces, inside the same multisampled target, so they are
       smoothed with the scene. Only the lines of surfaces that can be seen are drawn (see renderWireOverlay). */
    if (_wireOverlay && !_wireframe)
        renderWireOverlay(camera);

    glDisable(GL_CULL_FACE);

    /* Resolve the multisampled scene into the texture that bloom and the composite read */
    _compositor->resolve();

    if (!_wireframe)
    {
        /* Bloom */
        if (_enableBloom)
        {
            _bloom->use();
            _bloom->render(_compositor->texture());
        }
    }

    /* Composite render */
    glBindFramebuffer(GL_FRAMEBUFFER, _outputFramebuffer);
    glViewport(0, 0, _width, _height);
    glPolygonMode(GL_FRONT_AND_BACK, GL_FILL);

    _compositeShader->getShader().use();

    _compositeShader->setEnableBloom(_enableBloom);
    _compositeShader->setBloomStrength(_bloom->strength());
    _compositeShader->setEnableToneMapping(_enableToneMapping);
    /* Fullbright and wireframe colours are shown as they are, without tone
       mapping or bloom */
    _compositeShader->setFullbright(_fullbright);
    _compositeShader->setWireframe(_wireframe);

    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, _compositor->texture());
    _compositeShader->setTexture(0);

    if (_enableBloom)
    {
        glActiveTexture(GL_TEXTURE1);
        glBindTexture(GL_TEXTURE_2D, _bloom->texture());
        _compositeShader->setBloom(1);
    }

    _compositeShader->setGamma(_compositor->gamma());
    _compositeShader->setExposure(_compositor->exposure());

    _compositor->render();
}

static void setBounds(prc_context *ctx, Product *app_child, prc_api_tess *tess,
    Matrix4 matrix, uint8_t is_identity, Vector4 *minBound, Vector4 *maxBound)
{
    Vector4 min_bound;
    Vector4 max_bound;

    printf("setBounds: product=%s tess=%p type=%d bbox_min=[%g,%g,%g] bbox_max=[%g,%g,%g]\n",
        app_child->name(),
        (void *)tess,
        tess != NULL ? (int)tess->type : -1,
        tess != NULL ? tess->bounding_box_min[0] : 0.0,
        tess != NULL ? tess->bounding_box_min[1] : 0.0,
        tess != NULL ? tess->bounding_box_min[2] : 0.0,
        tess != NULL ? tess->bounding_box_max[0] : 0.0,
        tess != NULL ? tess->bounding_box_max[1] : 0.0,
        tess != NULL ? tess->bounding_box_max[2] : 0.0);

    /* A tessellation with no vertices has no box (all zeros, see
       prc_api_tess): it bounds nothing, so it stays out of the scene's */
    if (!tess->bound_box_initialized)
    {
        app_child->setBoundingBox(Vector4(0.0f), Vector4(0.0f));
        return;
    }

    app_child->setBoundingBox(tess->bounding_box_min, tess->bounding_box_max);

    /* Adjust the bounding boxes for the model by the matrix */
    if (!is_identity)
    {
        /* A rotation turns the box's two corners into corners that are no longer the least and the
           greatest: carry all eight and take the box of them */
        Vector4 lo = app_child->bboxMin();
        Vector4 hi = app_child->bboxMax();
        min_bound = Vector4(FLT_MAX);
        max_bound = Vector4(-FLT_MAX);
        for (int c = 0; c < 8; c++)
        {
            Vector4 corner = matrix * Vector4((c & 1) ? hi.x : lo.x, (c & 2) ? hi.y : lo.y,
                (c & 4) ? hi.z : lo.z, lo.w);

            min_bound.x = std::fmin(min_bound.x, corner.x);
            min_bound.y = std::fmin(min_bound.y, corner.y);
            min_bound.z = std::fmin(min_bound.z, corner.z);
            max_bound.x = std::fmax(max_bound.x, corner.x);
            max_bound.y = std::fmax(max_bound.y, corner.y);
            max_bound.z = std::fmax(max_bound.z, corner.z);
        }
        app_child->setBoundingBox(min_bound, max_bound);
    }

    min_bound = app_child->bboxMin();
    max_bound = app_child->bboxMax();

    minBound->x = std::fmin(min_bound.x, minBound->x);
    minBound->y = std::fmin(min_bound.y, minBound->y);
    minBound->z = std::fmin(min_bound.z, minBound->z);

    maxBound->x = std::fmax(max_bound.x, maxBound->x);
    maxBound->y = std::fmax(max_bound.y, maxBound->y);
    maxBound->z = std::fmax(max_bound.z, maxBound->z);
}

/* PRC_GRAPHICS_Removed (0x2000), as it appears in the high byte of a
   behaviour field, behavior_bit_field2: a product or item that has been
   removed and no longer appears (see prc_api_product). Adobe Acrobat does not
   draw it or anything under it; the viewer loads it switched off, so it can
   still be switched on from the model tree. */
#define PRC_REMOVED_BYTE2 0x20

static Matrix4 toMatrix4(const prc_api_transform &t)
{
    Matrix4 m = Matrix4(1.0f);

    m.columns[0] = Vector4((float)t.matrix[0], (float)t.matrix[1], (float)t.matrix[2], (float)t.matrix[3]);
    m.columns[1] = Vector4((float)t.matrix[4], (float)t.matrix[5], (float)t.matrix[6], (float)t.matrix[7]);
    m.columns[2] = Vector4((float)t.matrix[8], (float)t.matrix[9], (float)t.matrix[10], (float)t.matrix[11]);
    m.columns[3] = Vector4((float)t.matrix[12], (float)t.matrix[13], (float)t.matrix[14], (float)t.matrix[15]);
    return m;
}

/* A part or representation item with a local coordinate system
   (biased_local_coordinate_index) is placed by it within its parent's frame:
   nanoPRC gives its vertices in that system's frame. Sets app_node's model
   matrix to it, and folds it into matrix (for bounds); 1 if it has one. */
static bool placeByLocalCoordinateSystem(prc_context *ctx, prc_api_data data, const prc_api_part *item,
    Product *app_node, Matrix4 *matrix, uint8_t *is_identity)
{
    prc_api_transform own;
    Matrix4 m;

    /* the entity reference's system, then the item's own */
    if (prc_api_get_item_placement(ctx, data, item, &own) != 0 || own.is_identity)
        return false;
    m = toMatrix4(own);
    app_node->setModel(m);
    *matrix = *matrix * m;
    *is_identity = 0;
    return true;
}

void Scene::addRepItems(prc_context *ctx, prc_api_data data, prc_api_part *api_part,
    Product *app_product, Product *heap, uint32_t *product_count,
    Vector4 *minBound, Vector4 *maxBound, uint8_t is_identity, Matrix4 matrix,
    const prc_pdf_node_path &ownerProductPath)
{
    uint32_t k;
    prc_api_tess *tess;
    prc_api_tess *tess_line;

    app_product->createChildren(api_part->num_rep_items);

    for (k = 0; k < api_part->num_rep_items; k++)
    {
        const prc_api_part *item = &api_part->rep_items[k];
        Matrix4 item_matrix = matrix;
        uint8_t item_identity = is_identity;
        /* A removed item is loaded switched off, and kept out of the scene's
           bounds, so the view fits what is drawn. So is a hidden one that
           holds geometry (visible, resolved by nanoPRC as Adobe Acrobat does);
           a hidden set of items is not switched off itself, since an item
           below it can still be shown, but its hidden items are. */
        Vector4 removedMin = Vector4(FLT_MAX), removedMax = Vector4(-FLT_MAX);
        bool removed = (item->behavior_bit_field2 & PRC_REMOVED_BYTE2) != 0 ||
            (!item->visible && item->num_rep_items == 0);
        Vector4 *itemMin = removed ? &removedMin : minBound;
        Vector4 *itemMax = removed ? &removedMax : maxBound;

        Product *app_child = app_product->getChildFromHeap(k, heap, product_count);
        *product_count += 1;
        app_child->setParent(app_product);
        app_child->setName(api_part->rep_items[k].name);
        app_child->setPdfNodePath(item->node_path);
        app_child->setPdfParentNodePath(ownerProductPath);
        app_child->setModel(Matrix4(1.0f));
        placeByLocalCoordinateSystem(ctx, data, item, app_child, &item_matrix, &item_identity);
        if (removed)
            app_child->setEnabled(false);
        app_child->setBoundingBox(Vector4(0.0f), Vector4(0.0f));
        if (api_part->rep_items[k].attributes.num_base_attributes > 0)
        {
            app_child->setAttributes(&api_part->rep_items[k].attributes);
        }

        /* Get the tessellation for this model (part) */
        tess = prc_api_get_ri_tessellation(ctx, api_part, k);
        tess_line = prc_api_get_ri_line_tessellation(ctx, api_part, k);

        printf("addRepItems: rep_item=%s tess=%p tess_line=%p num_rep_items=%zu\n",
            api_part->rep_items[k].name,
            (void *)tess,
            (void *)tess_line,
            api_part->rep_items[k].num_rep_items);

        if (tess != NULL)
        {
            setBounds(ctx, app_child, tess, item_matrix, item_identity, itemMin,
                itemMax);

            /* Attach the model */
            app_child->attach(ctx, data, tess, *getTextRenderPtr());
            app_child->setTessIndex((int32_t)tess->tess_index);

            if (tess_line != NULL && tess_line->type == PRC_API_TESS_3D_Wire_Extra)
            {
                Product *line_companion = &heap[*product_count];
                *product_count += 1;

                line_companion->setParent(app_child);
                line_companion->setEnabled(_showExtraWireOverlays);
                line_companion->setModel(Matrix4(1.0f));
                line_companion->setBoundingBox(app_child->bboxMin(), app_child->bboxMax());
                line_companion->attach(ctx, data, tess_line, *getTextRenderPtr());

                app_child->setRenderCompanion(line_companion);
            }
        }
        if (api_part->rep_items[k].num_rep_items > 0)
        {
            /* This is a recursive case */
            addRepItems(ctx, data, api_part->rep_items + k, app_child, heap,
                product_count, itemMin, itemMax, item_identity, item_matrix,
                ownerProductPath);
        }
    }
}

/* The deepest assembly this method walks. It calls itself once for each level of the tree, and a tree can be
   4098 levels deep (the library's own limit), which on a 1 MB stack is more frames than there is room for.
   Real assemblies are some tens of levels deep. */
static const unsigned kMaxConvertDepth = 256;

/* A recursive method that will go through the tree that is provided by nanoPRC and
   convert it to the tree that is used by this application */
void Scene::convertTree(prc_context *ctx, prc_api_data data, prc_api_product *api_product,
                 Product *app_product, Product *heap, uint32_t *product_count,
                 Vector4 *minBound, Vector4 *maxBound, uint8_t *font_atlas_created,
                 const Matrix4 &parentMatrix, uint8_t parentIdentity, unsigned depth)
{
    if (depth > kMaxConvertDepth)
    {
        printf("convertTree: the assembly is more than %u levels deep, and what is below that is left out\n",
            kMaxConvertDepth);
        return;
    }

    uint8_t has_tess = prc_api_model_item_is_part(ctx, api_product);
    prc_api_tess *tess;
    prc_api_transform location = api_product->location;
    uint32_t num_children;
    uint32_t k;
    Matrix4 matrix = Matrix4(1.0f);
    uint8_t include_part;
    uint32_t start_index;
    uint32_t num_markups = prc_api_model_item_number_of_markups(ctx, api_product);
    uint8_t has_part = api_product->part != NULL;

    /* A removed product is loaded switched off, with everything under it, and
       kept out of the scene's bounds, so the view fits what is drawn */
    Vector4 removedMin = Vector4(FLT_MAX), removedMax = Vector4(-FLT_MAX);
    if (api_product->behavior_bit_field2 & PRC_REMOVED_BYTE2)
    {
        app_product->setEnabled(false);
        minBound = &removedMin;
        maxBound = &removedMax;
    }

    app_product->setName(api_product->name);
    app_product->setPdfNodePath(api_product->node_path);
    app_product->setIsPartNode(false);
    app_product->setPartNameSameAsProduct(false);
    if (!location.is_identity)
    {
        /* Set the tranformation matrix in the model*/
        matrix.columns[0] = Vector4((float)location.matrix[0], (float)location.matrix[1],
            (float)location.matrix[2], (float)location.matrix[3]);
        matrix.columns[1] = Vector4((float)location.matrix[4], (float)location.matrix[5],
            (float)location.matrix[6], (float)location.matrix[7]);
        matrix.columns[2] = Vector4((float)location.matrix[8], (float)location.matrix[9],
            (float)location.matrix[10], (float)location.matrix[11]);
        matrix.columns[3] = Vector4((float)location.matrix[12], (float)location.matrix[13],
            (float)location.matrix[14], (float)location.matrix[15]);

        app_product->setModel(matrix);
    }
    else
    {
        app_product->setModel(Matrix4(1.0f));
    }

    /* The product's place in the scene is its own location within its parent's, so the whole chain of
       locations from the root: the matrix is what the drawing composes down the tree (Product::update),
       and what the bounds must use, or everything below a placed sub-assembly is bounded where it is not
       drawn and the view centres on the wrong point. */
    const uint8_t world_identity = (parentIdentity != 0) && (location.is_identity != 0);
    const Matrix4 world_matrix = world_identity ? Matrix4(1.0f) : parentMatrix * matrix;

    if (api_product->attributes.num_base_attributes > 0)
    {
        app_product->setAttributes(&api_product->attributes);
    }
    *product_count += 1;

    include_part = (has_part != 0) &&
        (api_product->part->num_rep_items > 0 || api_product->part->tess != NULL);
    start_index = include_part ? 1 : 0;

    if (api_product->num_children > 0 || include_part)
    {
        num_children = api_product->num_children + include_part;
        app_product->createChildren(num_children); /* Get num_children ptr to ptrs */

        if (include_part)
        {
            /* Get the part child and set the parent as the product */
            Product *app_child = app_product->getChildFromHeap(0, heap, product_count);
            app_child->setParent(app_product);
            app_child->setName(api_product->part->name);
            app_child->setPdfNodePath(api_product->part->node_path);
            app_child->setIsPartNode(true);
            app_child->setPartNameSameAsProduct(api_product->part->name_same_as_product != 0);
            app_child->setModel(Matrix4(1.0f));

            /* The part can carry its own local coordinate system, and be
               removed, as its items can (see addRepItems) */
            Matrix4 part_matrix = world_matrix;
            uint8_t part_identity = world_identity;
            Vector4 partRemovedMin = Vector4(FLT_MAX), partRemovedMax = Vector4(-FLT_MAX);
            Vector4 *partMin = minBound, *partMax = maxBound;

            placeByLocalCoordinateSystem(ctx, data, api_product->part, app_child, &part_matrix, &part_identity);
            /* Hidden, as for an item (see addRepItems), when the part holds
               its geometry itself rather than in items */
            if ((api_product->part->behavior_bit_field2 & PRC_REMOVED_BYTE2) ||
                (!api_product->part->visible && api_product->part->num_rep_items == 0))
            {
                app_child->setEnabled(false);
                partMin = &partRemovedMin;
                partMax = &partRemovedMax;
            }

            if (api_product->part->attributes.num_base_attributes > 0)
            {
                app_child->setAttributes(&api_product->part->attributes);
            }
            *product_count += 1;

            printf("convertTree: part=%s direct_tess=%p num_rep_items=%zu\n",
                api_product->part->name,
                (void *)api_product->part->tess,
                api_product->part->num_rep_items);

            if (api_product->part->tess != NULL)
            {
                setBounds(ctx, app_child, api_product->part->tess, part_matrix,
                    part_identity, partMin, partMax);
                app_child->attach(ctx, data, api_product->part->tess,
                    *getTextRenderPtr());
            }

            if (api_product->part->num_rep_items > 0)
            {
                /* Add the RI items as children of the part child Product (app_child) */
                addRepItems(ctx, data, api_product->part, app_child, heap, product_count,
                    partMin, partMax, part_identity, part_matrix, api_product->node_path);
            }
        }

        /* Now go through the children that this may have beyond the part we just added.
           If we have a "3D PMI" product that is when the markups are stuffed */
        for (size_t i = 0; i < api_product->num_children; i++)
        {
            Product *app_child = app_product->getChildFromHeap(i + start_index, heap, product_count); /* Note no + after this as it occurs in convertTree */
            app_child->setParent(app_product);
            convertTree(ctx, data, api_product->children + i, app_child, heap,
                product_count, minBound, maxBound, font_atlas_created, world_matrix, world_identity, depth + 1);
        }
    }

    if (num_markups > 0)
    {
        /* This should be essentially a "3D PMI" node with layout tessellations as children */
        app_product->createChildren(num_markups); /* Get num_markups ptr to ptrs */

        for (k = 0; k < num_markups; k++)
        {
            /* A markup that is hidden (see prc_api_markup.visible) is loaded switched off, and kept out of
               the scene's bounds so the view fits what is drawn, as a removed item is. Adobe Acrobat does not
               draw it. */
            const bool hiddenMarkup = !api_product->markup[k].visible;
            Vector4 hiddenMin = Vector4(FLT_MAX), hiddenMax = Vector4(-FLT_MAX);
            Vector4 *markupMin = hiddenMarkup ? &hiddenMin : minBound;
            Vector4 *markupMax = hiddenMarkup ? &hiddenMax : maxBound;

            /* If it has both graphics and text primitives we will create a
             * parent and then two children, one for the graphics and one for
             * the text. If it has only graphics or only text, we will not create
             * the parent */
            tess = prc_api_get_markup_tessellation(ctx, api_product, k);
            if (tess == NULL)
            {
                /* No tessellation resolved for this markup (e.g. an invalid or
                   unresolved biased_index_tessellation in the file). Still
                   create a tree node for consistency, but skip geometry/bounds
                   since there is nothing to read -- dereferencing a NULL tess
                   here would crash. */
                Product *app_child = app_product->getChildFromHeap(k, heap, product_count);
                *product_count += 1;
                app_child->setParent(app_product);
                app_child->setName(api_product->markup[k].name);
                app_child->setPdfNodePath(api_product->markup[k].node_path);
                app_child->setPdfParentNodePath(api_product->node_path);
                if (hiddenMarkup)
                    app_child->setEnabled(false);
                app_child->setModel(Matrix4(1.0f));
                continue;
            }
            uint8_t needs_parent = (tess->num_line_primitives > 0 && tess->num_text_primitives > 0);

            if (needs_parent)
            {
                /* Create the parent for this markup */
                Product *app_markup_parent = app_product->getChildFromHeap(k, heap, product_count);
                *product_count += 1;

                app_markup_parent->createChildren(2);
                app_markup_parent->setParent(app_product);
                app_markup_parent->setName(api_product->markup[k].name);
                app_markup_parent->setPdfNodePath(api_product->markup[k].node_path);
                app_markup_parent->setPdfParentNodePath(api_product->node_path);
                if (hiddenMarkup)
                    app_markup_parent->setEnabled(false);
                app_markup_parent->setModel(Matrix4(1.0f));
                setBounds(ctx, app_markup_parent, tess, world_matrix, world_identity, markupMin,
                    markupMax);

                /* Set the the markup (non-text) child */
                Product *app_child = app_markup_parent->getChildFromHeap(0, heap, product_count);
                *product_count += 1;
                app_child->setParent(app_markup_parent);

                /* Append a _1 to the name */
                std::string markup_name = std::string(api_product->markup[k].name) + "_1";
                app_child->setName(markup_name.c_str());

                app_child->setModel(Matrix4(1.0f));
                setBounds(ctx, app_child, tess, world_matrix, world_identity, markupMin,
                    markupMax);
                app_child->attach(ctx, data, tess, *getTextRenderPtr());

                /* Now handle the text portion */
                Product *app_child_text = app_markup_parent->getChildFromHeap(1, heap, product_count);
                *product_count += 1;
                app_child_text->setParent(app_markup_parent);

                /* Append a _2 to the name */
                std::string markup_name2 = std::string(api_product->markup[k].name) + "_2";
                app_child_text->setName(markup_name2.c_str());

                app_child_text->setModel(Matrix4(1.0f));
                setBounds(ctx, app_child_text, tess, world_matrix, world_identity, markupMin,
                    markupMax);
                app_child_text->attachTextContent(ctx, data, tess, *getTextRenderPtr());
            }
            else if (tess->num_line_primitives > 0 || tess->num_text_primitives > 0)
            {
                Product *app_child = app_product->getChildFromHeap(k, heap, product_count);
                *product_count += 1;
                app_child->setParent(app_product);

                /* Get the tessellation for this model (part) */
                tess = prc_api_get_markup_tessellation(ctx, api_product, k);
                app_child->setName(api_product->markup[k].name);
                app_child->setPdfNodePath(api_product->markup[k].node_path);
                app_child->setPdfParentNodePath(api_product->node_path);
                if (hiddenMarkup)
                    app_child->setEnabled(false);
                app_child->setModel(Matrix4(1.0f));
                setBounds(ctx, app_child, tess, world_matrix, world_identity, markupMin,
                    markupMax);

                /* Just a single child for this markup */
                if (tess->num_line_primitives > 0)
                {
                    app_child->attach(ctx, data, tess, *getTextRenderPtr());
                }
                else if (tess->num_text_primitives > 0)
                {
                    app_child->attachTextContent(ctx, data, tess, *getTextRenderPtr());
                }
            }
            else if (tess->num_line_primitives == 0 && tess->num_text_primitives == 0)
            {
                /* No geometry for this markup, but we still want to create a node for it in the tree */
                Product *app_child = app_product->getChildFromHeap(k, heap, product_count);
                *product_count += 1;
                app_child->setParent(app_product);
                app_child->setName(api_product->markup[k].name);
                app_child->setPdfNodePath(api_product->markup[k].node_path);
                app_child->setPdfParentNodePath(api_product->node_path);
                if (hiddenMarkup)
                    app_child->setEnabled(false);
                app_child->setModel(Matrix4(1.0f));
                setBounds(ctx, app_child, tess, world_matrix, world_identity, markupMin,
                    markupMax);
                /* Just don't attach it though */
            }
        }
    }
}

static bool enableAncestorsOfEnabledChildren(Product *node)
{
    if (node == nullptr)
        return false;

    bool anyChildEnabled = false;
    for (uint32_t i = 0; i < node->numChildren(); i++)
    {
        if (enableAncestorsOfEnabledChildren(node->children()[i]))
            anyChildEnabled = true;
    }

    if (anyChildEnabled)
        node->setEnabled(true);

    return node->enabled();
}

void Scene::applyViewNodeOverrides(int viewIndex)
{
    for (uint32_t p = 0; p != _nproducts; p++)
        _products[p].resetToBaseViewState();

    if (viewIndex < 0 || static_cast<size_t>(viewIndex) >= _viewNodeOverrides.size())
        return;

    const std::vector<ViewNodeOverride> &overrides = _viewNodeOverrides[viewIndex];

    /* Pass 1: apply transforms, opacities, and visible=0 hides */
    for (size_t i = 0; i != overrides.size(); i++)
    {
        const ViewNodeOverride &ov = overrides[i];
        if (ov.product == nullptr)
            continue;

        if (ov.hasTransform)
            ov.product->setModel(ov.transform);
        if (ov.hasOpacity)
            ov.product->applyOpacityOverride(ov.opacity);
        if (!ov.visible)
            ov.product->setEnabled(false);
    }

    /* Pass 2: apply visible=1 shows and keep ancestor chain enabled so
       Product::render reaches visible children inside a hidden assembly */
    for (size_t i = 0; i != overrides.size(); i++)
    {
        const ViewNodeOverride &ov = overrides[i];
        if (ov.product == nullptr || !ov.visible)
            continue;

        ov.product->setEnabled(true);
        for (Product *parent = ov.product->parent(); parent != nullptr; parent = parent->parent())
        {
            parent->setEnabled(true);
        }
    }

    /* Keep ancestor nodes enabled whenever any descendant remains enabled */
    enableAncestorsOfEnabledChildren(&_products[0]);
}

void Scene::load(const char *infile, Camera *camera, bool memoryLeakCheck, bool exactGeomOnly)
{
    uint32_t tess_offset = 0;
    uint32_t num_models, num_products;
    uint32_t total_models = 0;
    uint32_t total_products = 0;
    uint32_t num_proc, num_parts, num_markups;
    char *model_name = NULL;
    prc_api_product *model_tree;
    uint32_t totalTesselations;
    uint32_t totalExactGeomTess;
    uint32_t totalLineTesselations;
    int code;
    uint32_t i, j, k;
    int context_release_code;
    uint32_t exact_geom_object_count = 0;

    prc_context *ctx = prc_api_new_context(NULL);
    if (ctx == NULL)
    {
        printf("Scene::load: prc_api_new_context failed\n");
        exit(1);
    }

    /* Do all the parsing */
    prc_api_data data = prc_api_open_contents(ctx, infile);
    if (data == NULL)
    {
        /* If memory checking enabled this should catch any leaks that might
           occur due to a parsing error. Those should have been handled
           but this will provide a report if PRC_DEBUG_MEMORY is defined. */
        printf("Scene::load: prc_api_open_contents failed\n");
        prc_api_print_error_stack(ctx);
        code = prc_api_release_context(ctx);
        exit(1);
    }
    prc_api_print_error_stack(ctx);

    /* Lets create the model tree. */
    code = prc_api_prep_model_tree(ctx, data, &num_parts, &num_products, &num_markups);
    if (code < 0)
    {
        printf("Scene::load: prc_api_prep_model_tree failed\n");
        prc_api_print_error_stack(ctx);
        exit(1);
    }

    code = prc_api_create_model_tree(ctx, data, &model_tree, num_parts,
                                     num_products, num_markups);
    if (code < 0)
    {
        printf("Scene::load: prc_api_create_model_tree failed\n");
        prc_api_print_error_stack(ctx);
        exit(1);
    }

    /* Get the total number of tessellations we need, based upon the parts,
       the styles, the markups. Parts that use the same tessellation/style but just
       vary in spatial transformations will be using the same vertex information.
       Of course we still have to worry about the various faces of the
       tessellations.  Also, we may have to add line (wire) type tessellations
       when we in fact have a 3D compressed or 3D uncompressed tessellation.
       The compressed ones, we add line data for the extreme crease angles (not
       in the spec but Adobe does this) and we can have line data in the uncompressed
       tessellation */
    code = prc_api_get_number_tessellations(ctx, data, model_tree, &totalTesselations,
                                            &totalLineTesselations, &totalExactGeomTess,
                                            exactGeomOnly ? 1 : 0);
    if (code < 0)
    {
        printf("Scene::load: prc_api_get_number_tessellations failed\n");
        prc_api_print_error_stack(ctx);
        exit(1);
    }
    prc_api_tess *tesses = new prc_api_tess[totalTesselations]();
    prc_api_tess *tesses_line = NULL;
    prc_api_tess *tesses_exact = NULL;
    uint32_t line_tess_index = 0;

    if (tesses == NULL)
    {
        printf("Scene::load: failed to allocate tessellation array\n");
        exit(1);
    }
    if (totalLineTesselations > 0)
    {
        /* Zeroed, so that a slot never filled has no face array to free. */
        tesses_line = new prc_api_tess[totalLineTesselations]();
        if (tesses_line == NULL)
        {
            printf("Scene::load: failed to allocate line tessellation array\n");
            exit(1);
        }
    }

    /* Lets go through all the tessellations and get the data assigning it to
       the part and markups. We have to worry about different faces due to
       the styles that can vary across them.  Also, the 3D tessellations
       can generate line (wire) tessellations */
    for (k = 0; k < totalTesselations; k++)
    {
        prc_api_tess &tess = tesses[k];
        uint8_t has_line = 0;
        prc_api_tess *tess_line;

        if (totalLineTesselations > 0)
        {
            tess_line = &tesses_line[line_tess_index];
        }
        else
        {
            tess_line = NULL;
        }

        uint32_t nFaces = prc_api_get_number_faces(ctx, data, k);

        /* If we are dealing with a compressed tessellation, force nFaces
           to one as prc_api_get_tessellation_vertices will handle this
           appropriately */
        if (prc_api_get_tessellation_type(ctx, data, k) == PRC_API_TESS_3D_Compressed)
        {
            nFaces = 1;
        }

        tess.num_faces = nFaces;
        tess.tess_faces = new prc_api_face[nFaces]();

        int code = prc_api_initialize_tessellation(ctx, data, model_tree, k, &tess,
                                                   tess_line, &has_line);
        if (code < 0)
        {
            printf("Scene::load: prc_api_initialize_tessellation failed\n");
            prc_api_print_error_stack(ctx);
            exit(1);
        }

        /* Tess line sits in parallel in terms of faces with tess */
        if (has_line)
        {
            tess_line->num_faces = nFaces;
            tess_line->tess_faces = new prc_api_face[nFaces]();
        }

        if (tess.type == PRC_API_TESS_UNKNOWN)
        {
            /* Who knows what this is all about. */
            continue;
        }

        if (tess.type == PRC_API_TESS_3D_Wire ||
            tess.type == PRC_API_TESS_MarkUp)
        {
            /* 3D wire case and 3D markup cases */
            code = prc_api_get_tessellation_vertices(ctx, data, k, 0, NULL, &tess);
            if (code < 0)
            {
                printf("Scene::load: prc_api_get_tessallation_vertices failed\n");
                prc_api_print_error_stack(ctx);
                exit(1);
            }
        }
        else
        {
            for (j = 0; j < tess.num_faces; j++)
            {
                code = prc_api_get_tessellation_vertices(ctx, data, k, j,
                    tess.tess_faces + j, &tess);
                if (code < 0)
                {
                    printf("Scene::load: prc_api_get_tessallation_vertices failed\n");
                    prc_api_print_error_stack(ctx);
                    exit(1);
                }
            }
        }

        /* This is a special case where we have wire data in the 3D tessellation
           data, or we have added wire data in the compressed 3D tessellation.
           This gets put into a hidden object in the model tree */
        if (has_line)
        {
            /* We have a line tessellation to add for this model. Get the line
               tessellation data. Note if it is a 3D tessellation some faces may
               have lines and some may not. */
            for (j = 0; j < tess.num_faces; j++)
            {
                 code = prc_api_get_line_tessellation_vertices(ctx, data, k, j,
                     tess_line->tess_faces + j, tess_line);
                if (code < 0)
                {
                    printf("Scene::load: prc_api_get_line_tessallation_vertices failed\n");
                    prc_api_print_error_stack(ctx);
                    exit(1);
                }
            }
            line_tess_index++;
        }
    }

    /* Now deal with any of the exact geometry tessellations. These are wrapped
       in a shell that has faces. So an extra layer. The number totalExactGeomTess
       is related to the sum over exact_geom_object_count over the number of shells
       in the exact geom count and over the number of face in the shell. We 
       will pack these into a single "object" tessellation that is also actually
       broken into shells and faces */
    if (totalExactGeomTess > 0)
    {
        exact_geom_object_count = prc_api_get_number_exact_geom_objects(ctx, data);
        uint32_t tess_count = 0;
        uint32_t shell_count, face_count;

        tesses_exact = new prc_api_tess[exact_geom_object_count]();
        if (tesses_exact == NULL)
        {
            printf("Scene::load: failed to allocate exact tessellation array\n");
            exit(1);
        }

        for (k = 0; k < exact_geom_object_count; k++)
        {
            /* Lets do some initialization of the api_tess */
            memset(&tesses_exact[k], 0, sizeof(prc_api_tess));

            /* Get the number of shells */
            shell_count = prc_api_get_number_exact_geom_shells(ctx, data, k);
            tesses_exact[k].num_shells = shell_count;

            /* Allocate the shells */
            tesses_exact[k].shells = new prc_api_shell[shell_count]();
            if (tesses_exact[k].shells == NULL)
            {
                printf("Scene::load: failed to allocate exact tessellation shell array\n");
                exit(1);
            }

            for (j = 0; j < shell_count; j++)
            {
                face_count = prc_api_get_number_exact_geom_faces(ctx, data, k, j);
                tesses_exact[k].shells[j].num_faces = face_count;
                tesses_exact[k].shells[j].shell_faces = new prc_api_face[face_count]();
                if (tesses_exact[k].shells[j].shell_faces == NULL)
                {
                    printf("Scene::load: failed to allocate exact tessellation face array\n");
                    exit(1);
                }

                for (i = 0; i < face_count; i++)
                {
                    code = prc_api_get_exact_geometry_tessellation_vertices(ctx,
                                data, model_tree, k, j, i, tess_count, tesses_exact);
                    tess_count++;
                    if (code < 0)
                    {
                        printf("Scene::load: prc_api_get_exact_geometry_tessallation_vertices failed\n");
                        prc_api_print_error_stack(ctx);
                        exit(1);
                    }
                }
            }
        }
    }

    Vector4 min_bound;
    Vector4 max_bound;

    /* FLT_MIN is the smallest positive float, not the most negative: a start
       of FLT_MIN stretched the box of a model lying wholly at negative
       coordinates out to the origin */
    max_bound.x = -FLT_MAX;
    max_bound.y = -FLT_MAX;
    max_bound.z = -FLT_MAX;
    min_bound.x = FLT_MAX;
    min_bound.y = FLT_MAX;
    min_bound.z = FLT_MAX;

    /* Allocate 3x on the markups in case we have text and lines (parent plus
       one for text and one for lines)*/
    _nproducts = num_products + num_parts + 3 * num_markups + totalLineTesselations;
    _products = new Product[_nproducts];
    uint32_t product_index = 0;
    uint8_t font_atlas_created = 0;

    /* This is used to emit the vertices for the text drawing which are determined
       during the tree conversion. */
    _textRenderer = new Graphics2D();
    _textRenderer->load();

    convertTree(ctx, data, model_tree, &_products[0], _products,
        &product_index, &min_bound, &max_bound, &font_atlas_created);

    for (uint32_t p = 0; p != _nproducts; p++)
        _products[p].captureBaseViewState();

    _bbox_min[0] = min_bound.x;
    _bbox_min[1] = min_bound.y;
    _bbox_min[2] = min_bound.z;
    _bbox_max[0] = max_bound.x;
    _bbox_max[1] = max_bound.y;
    _bbox_max[2] = max_bound.z;

    /* Lets get the camera views if we have any. Always add the viewer
       default one in case all the other views are terrible */
    uint32_t num_views = prc_api_get_number_of_view(ctx, data);
    auto addDefaultView = [&]() {
        /* Create a default view based on bounding box */
        Vector3 max = Vector3(_bbox_max[0], _bbox_max[1], _bbox_max[2]);
        Vector3 min = Vector3(_bbox_min[0], _bbox_min[1], _bbox_min[2]);
        float diagonal = (max - min).length();
        Vector3 center = Vector3((_bbox_max[0] + _bbox_min[0]) * 0.5f,
            (_bbox_max[1] + _bbox_min[1]) * 0.5f,
            (_bbox_max[2] + _bbox_min[2]) * 0.5f);

        /* Nothing bounded (no tessellation with vertices) leaves the box
           inside out; take the fallback setCameraInitialPosition takes, not
           a view built from infinities, which draws a black frame */
        if (!(max.x >= min.x && max.y >= min.y && max.z >= min.z) ||
            !std::isfinite(diagonal) || diagonal <= 1e-4f)
        {
            center = Vector3(0.0f, 0.0f, 0.0f);
            diagonal = 100.0f;
        }

        /* Position camera at a reasonable distance to see the entire object */
        float distance = diagonal * 1.5f;

        /* Create a standard isometric-style view similar to CAD applications
           Pitch ~-30 degrees (looking down), Yaw ~45 degrees (from front-right) */
        float pitch = -30.0f;
        float yaw = 45.0f;
        float roll = 0.0f;

        /* Build rotation matrices matching Camera::update() convention */
        double pitch_rad = mutil::radians((double)pitch);
        double yaw_rad = mutil::radians((double)yaw);
        double roll_rad = mutil::radians((double)roll);

        /* These match the rotation order in Camera::update(): R_phi * R_theta * R_psi */
        Matrix3 R_yaw = Matrix3(1, 0, 0,
            0, std::cos(yaw_rad), -std::sin(yaw_rad),
            0, std::sin(yaw_rad), std::cos(yaw_rad));

        Matrix3 R_pitch = Matrix3(std::cos(pitch_rad), 0, std::sin(pitch_rad),
            0, 1, 0,
            -std::sin(pitch_rad), 0, std::cos(pitch_rad));

        Matrix3 R_roll = Matrix3(std::cos(roll_rad), -std::sin(roll_rad), 0,
            std::sin(roll_rad), std::cos(roll_rad), 0,
            0, 0, 1);

        Matrix3 R = R_roll * R_pitch * R_yaw;

        /* Transform the camera's forward direction (+Z in camera space) by rotation */
        Vector3 camera_forward = Vector3(R.columns[2].x, R.columns[2].y, R.columns[2].z);

        /* Position camera behind the object (opposite of forward direction) */
        Vector3 position = center - camera_forward * distance;

        /* Build PRC camera matrix (column-major: 3x3 rotation + position) */
        double default_matrix[12] = {
            R.columns[0].x, R.columns[0].y, R.columns[0].z,
            R.columns[1].x, R.columns[1].y, R.columns[1].z,
            R.columns[2].x, R.columns[2].y, R.columns[2].z,
            position.x, position.y, position.z
        };

        /* Center of orbit distance */
        double camera_z_orbit = distance;
        char default_name[] = "viewer default";

        camera->addView(default_matrix, camera_z_orbit, static_cast<int>(num_views), default_name, NULL);
    };

    if (num_views > 0)
    {
        double *matrix;
        double camera_z;
        char *name;

        camera->setNumViews(num_views + 1);
        prc_api_view view;
        _viewNodeOverrides.resize(num_views);

        for (uint32_t i = 0; i < num_views; i++)
        {
            code = prc_api_get_view(ctx, data, i, &view);
            if (code < 0)
            {
                printf("Scene::load: prc_api_get_view failed\n");
                prc_api_print_error_stack(ctx);
                exit(1);
            }

            if (view.node_array != nullptr && view.node_array_size > 0)
            {
                for (uint32_t j = 0; j < view.node_array_size; j++)
                {
                    const prc_api_node_array &entry = view.node_array[j];
                    prc_pdf_node_path target_path, parent_path;

                    int decoded = prc_api_decode_pdf_node_path(ctx, entry.name, &target_path, &parent_path);
                    if (decoded != 0)
                        continue;

                    for (uint32_t p = 0; p < _nproducts; p++)
                    {
                        if (prc_api_pdf_node_path_equals(&_products[p].pdfNodePath(), &target_path) &&
                            (!parent_path.valid || prc_api_pdf_node_path_equals(&_products[p].pdfParentNodePath(), &parent_path)))
                        {
                            ViewNodeOverride ov;
                            ov.product = &_products[p];
                            ov.visible = (entry.visible != 0);

                            ov.hasOpacity = (entry.opacity >= 0.0 && entry.opacity < 0.999);
                            ov.opacity = static_cast<float>(entry.opacity);

                            bool anyNonZero = false;
                            for (int m = 0; m != 12; m++)
                            {
                                if (entry.transform[m] != 0.0)
                                {
                                    anyNonZero = true;
                                    break;
                                }
                            }
                            ov.hasTransform = (entry.has_transform != 0);
                            ov.transform = Matrix4(1.0f);
                            if (ov.hasTransform)
                            {
                                ov.transform.columns[0] = Vector4((float)entry.transform[0], (float)entry.transform[1], (float)entry.transform[2], 0.0f);
                                ov.transform.columns[1] = Vector4((float)entry.transform[3], (float)entry.transform[4], (float)entry.transform[5], 0.0f);
                                ov.transform.columns[2] = Vector4((float)entry.transform[6], (float)entry.transform[7], (float)entry.transform[8], 0.0f);
                                ov.transform.columns[3] = Vector4((float)entry.transform[9], (float)entry.transform[10], (float)entry.transform[11], 1.0f);
                            }
                            _viewNodeOverrides[i].push_back(ov);
                            break;
                        }
                    }
                }
#if 0
                /* Sanity-check all /NA entries in this view against _products */
                uint32_t matched = 0;
                for (uint32_t j = 0; j < view.node_array_size; j++)
                {
                    const prc_api_node_array &entry = view.node_array[j];
                    prc_pdf_node_path target_path, parent_path;
                    int dec = prc_api_decode_pdf_node_path(ctx, entry.name, &target_path, &parent_path);
                    bool found = false;

                    if (dec == 0)
                    {
                        for (uint32_t p = 0; p < _nproducts; p++)
                        {
                            if (prc_api_pdf_node_path_equals(&_products[p].pdfNodePath(), &target_path) &&
                                (!parent_path.valid || prc_api_pdf_node_path_equals(&_products[p].pdfParentNodePath(), &parent_path)))
                            {
                                found = true;
                                break;
                            }
                        }
                    }
                    if (found)
                        matched++;
                    else
                        printf("[NA Miss] view='%s' idx=%u name='%s' dec=%d\n",
                            view.external_name ? view.external_name : "(unnamed)",
                            j, entry.name ? entry.name : "(null)", dec);
                }
                printf("[NA Check] view='%s': matched %u / %u\n",
                    view.external_name ? view.external_name : "(unnamed)",
                    matched, view.node_array_size);
#endif
            }

            camera->addView(view.camera_to_world_matrix, view.center_orbit_z, i, view.external_name, &view);
        }

        addDefaultView();
    }
    else
    {
        camera->setNumViews(1);
        addDefaultView();
    }
    /* Set the initial camera position based on bounding box */
   // setCameraInitialPosition(camera);

    /* Clean up */
    prc_api_release_data(ctx, data, tesses, totalTesselations, tesses_line,
        totalLineTesselations, tesses_exact, exact_geom_object_count, model_tree);

    for (uint32_t i = 0; i < totalTesselations; i++)
        delete[] tesses[i].tess_faces;
    delete[] tesses;

    if (totalLineTesselations > 0)
    {
        for (uint32_t i = 0; i < totalLineTesselations; i++)
            delete[] tesses_line[i].tess_faces;
        delete[] tesses_line;
    }

    if (totalExactGeomTess > 0)
    {
        delete[] tesses_exact;
    }

    context_release_code = prc_api_release_context(ctx);
    if (memoryLeakCheck && context_release_code == PRC_API_MEMORY_LEAK_DETECTED)
    {
        printf("Scene::load: memory leak detected while releasing PRC context\n");
        exit(PRC_API_MEMORY_LEAK_DETECTED);
    }

    _meshShader = new MeshShader();
    _meshShader->load();

    _skyboxShader = new SkyboxShader();
    _skyboxShader->load();

    _skybox = new Skybox();
    _skybox->load();

    _groundPlane = new Mesh();
    _groundPlane->load(GL_TRIANGLES, kPlaneVertices, 4, kPlaneIndices, 6);
    *_groundPlane->material() = kMaterial;

    _compositeShader = new CompositeShader();
    _compositeShader->load();

    _compositor = new Compositor();
    _compositor->load();

    _bloom = new Bloom();
    _bloom->load();
}

void Scene::unload()
{
    if (_bloom)
        delete _bloom, _bloom = nullptr;

    if (_compositor)
        delete _compositor, _compositor = nullptr;

    if (_compositeShader)
        delete _compositeShader, _compositeShader = nullptr;

    if (_shadowMap)
        delete _shadowMap, _shadowMap = nullptr;

    if (_shadowShader)
        delete _shadowShader, _shadowShader = nullptr;

    if (_skybox)
        delete _skybox, _skybox = nullptr;

    if (_skyboxShader)
        delete _skyboxShader, _skyboxShader = nullptr;

    if (_meshShader)
        delete _meshShader, _meshShader = nullptr;

    if (_products)
        delete[] _products, _products = nullptr;
}

void Scene::resize(int width, int height, float renderScale, int shadowResolution, bool enableShadows)
{
    _width = width;
    _height = height;

    _renderWidth = static_cast<int>(width * renderScale);
    _renderHeight = static_cast<int>(height * renderScale);

    _compositor->resize(_renderWidth, _renderHeight);
    _bloom->resize(_renderWidth, _renderHeight);

    if (enableShadows)
    {
        if (!_shadowShader)
        {
            _shadowShader = new ShadowShader();
            _shadowShader->load();
        }

        if (_shadowMap)
            delete _shadowMap, _shadowMap = nullptr;

        _shadowMap = new ShadowMap();
        _shadowMap->load(shadowResolution);
    }
    else
    {
        if (_shadowShader)
            delete _shadowShader, _shadowShader = nullptr;

        if (_shadowMap)
			delete _shadowMap, _shadowMap = nullptr;
    }
}

Scene::Scene() : _products(nullptr), _nproducts(0),
                 _meshShader(nullptr),
                 _skybox(nullptr), _skyboxShader(nullptr),
				 _wireframe(false), _wireOverlay(false), _wireOverlayColor(Vector3(0.04f, 0.04f, 0.04f)),
                 _overrideEmbeddedBackground(false),
                 _groundPlane(nullptr),
                 _groundHeight(-10.0f), _groundSize(Vector2(100.0f, 100.0f)), _enableGround(false),
                 _shadowShader(nullptr), _shadowMap(nullptr),
                 _compositeShader(nullptr), _compositor(nullptr),
                 _fullbright(false), _ambientWeight(1.0f), _diffuseWeight(1.0f), _fillIntensity(kDefaultFillIntensity),
                 _normalDebugMode(0), _backfaceCull(false),
                 _enableBloom(true), _bloom(nullptr),
                 _enableToneMapping(true), _enableMotion(true),
                 _showExtraWireOverlays(false),
                 _width(0), _height(0), _textRenderer(nullptr),
                 _renderWidth(0), _renderHeight(0), _outputFramebuffer(0)
{
}

Scene::~Scene()
{
    unload();
}

void Scene::renderWireOverlay(Camera *camera) const
{
    /* The solid surfaces are already drawn, and their depth is a little behind where it is (a polygon offset
       on the fill, see Product::render). The edges of their triangles are drawn on top with the depth test on
       and depth writes off: an edge of a surface that can be seen is at its true depth, in front of the pushed-back
       fill, and passes; an edge of a surface that something else hides is behind that something's depth, and does
       not. The lines are also pulled toward the camera a little (a line polygon offset, in Product::render), so
       they do not break up where they meet the surface at a slant. */
    glPolygonMode(GL_FRONT_AND_BACK, GL_LINE);
    glDepthFunc(GL_LEQUAL);
    glDepthMask(GL_FALSE);
    glEnable(GL_DEPTH_TEST);

    renderModels(camera, true);

    glDisable(GL_POLYGON_OFFSET_LINE);
    glDepthMask(GL_TRUE);
    glDepthFunc(GL_LESS);
    glPolygonMode(GL_FRONT_AND_BACK, GL_FILL);

    /* Back to the settings of the solid pass for whatever is drawn next */
    _meshShader->setWireframe(false);
    _meshShader->setWireOverlayPass(false);
}

void Scene::renderModels(Camera *camera, bool wireOverlay) const
{
    _meshShader->getShader().use();

    /* Camera */
    _meshShader->setView(camera->view());
    _meshShader->setProjection(camera->projection());
    _meshShader->setViewPos(camera->position());

    {
        /* Markup placed in pixels (labels, Frame Draw lines) is sized against the viewport drawn to */
        GLint viewport[4];
        glGetIntegerv(GL_VIEWPORT, viewport);
        _meshShader->setViewport((float)viewport[2], (float)viewport[3]);
    }

    /* Lighting */
    _meshShader->setDirLight(_dirLight);
    _meshShader->setPointLight(_pointLight);
    /* The fill light shines from the camera: toward it is against the way the camera looks */
    {
        /* Its highlight shines from up and to the left of the camera, as Adobe Acrobat's does: on a ball it
           sits up and to the left of the ball's centre */
        const Vector3 toward_highlight = -camera->front() * 0.58f + camera->up() * 0.52f - camera->right() * 0.62f;

        _meshShader->setFillLight(-camera->front(), toward_highlight, _fillIntensity);
    }
    _meshShader->setSkyColorHorizon(_skybox->horizonColor());
    _meshShader->setSkyColorZenith(_skybox->zenithColor());

    /* The wireframe view draws everything in red; the overlay of solid + wireframe draws the triangle edges in
       its own colour, and only the triangle meshes (see Product::render) */
    _meshShader->setWireframe(_wireframe || wireOverlay);
    _meshShader->setWireColor(wireOverlay ? _wireOverlayColor : Vector3(1.0f, 0.0f, 0.0f));
    _meshShader->setWireOverlayPass(wireOverlay);
    _meshShader->setFullbright(_fullbright);
    _meshShader->setAmbientWeight(_ambientWeight * (1.0f - (1.0f - kAmbientWithFill) * clamp(_fillIntensity / kDefaultFillIntensity, 0.0f, 1.0f)));
    _meshShader->setDiffuseWeight(_diffuseWeight);
    _meshShader->setDebugMode(_normalDebugMode);

    /* Shadow mapping */
    if (_shadowMap)
    {
        _meshShader->setLightSpaceMatrix(_shadowMap->lightSpaceMatrix());
        _meshShader->setShadowMap(SHADOW_MAP_TEXTURE_UNIT);
        glActiveTexture(GL_TEXTURE0 + SHADOW_MAP_TEXTURE_UNIT);
        glBindTexture(GL_TEXTURE_2D, _shadowMap->depthMap());

        _meshShader->setEnableShadows(true);
    }
    else
        _meshShader->setEnableShadows(false);

    /* Render products.  Start out at root and work through the children */
    Product &root = _products[0];
    root.update();

    float diag = (bboxMax() - bboxMin()).length();
    float planeBias = (std::isfinite(diag) && diag > 1e-4f) ? (diag * 1e-4f) : 1e-3f;

    std::vector<WorldClipPlane> activePlanes;
    if (_products != nullptr && _nproducts > 0 && !_crossSections.empty())
    {
        activePlanes = buildWorldClipPlanes(_crossSections, _products[0].localToWorld(), planeBias);
    }

    int numPlanes = static_cast<int>(activePlanes.size());
    if (numPlanes > 0)
    {
        Vector4 planeVecs[6];
        Vector3 interColors[6];
        for (int i = 0; i < numPlanes; ++i)
        {
            planeVecs[i] = activePlanes[i].plane;
            interColors[i] = activePlanes[i].intersectionColor;
            glEnable(GL_CLIP_DISTANCE0 + i);
        }
        float diag = (bboxMax() - bboxMin()).length();
        float bandWidth = (std::isfinite(diag) && diag > 1e-4f) ? (diag * 0.004f) : 0.05f;
        _meshShader->setClipPlanes(numPlanes, planeVecs, interColors, bandWidth);
    }
    else
    {
        _meshShader->setClipPlanes(0, nullptr, nullptr, 0.0f);
    }

    root.render(_meshShader);

    for (int i = 0; i < numPlanes; ++i)
    {
        glDisable(GL_CLIP_DISTANCE0 + i);
    }
    _meshShader->setClipPlanes(0, nullptr, nullptr, 0.0f);

    /* Markup text last and with no depth test, so a label is never behind a lead line or the model */
    /* A label's quads face the camera whichever way round they are wound, so back-face culling must not
       reach them, or the labels vanish when it is on */
    glDisable(GL_CULL_FACE);
    /* No labels in the overlay: they are drawn in the solid pass and are not made of surfaces */
    if (!wireOverlay)
        root.renderText(_meshShader);
    if (_backfaceCull)
        glEnable(GL_CULL_FACE);

    /* Render ground */
    if (_enableGround && 0)
    {
        _meshShader->setModel(_groundModel);
        _meshShader->setMaterial(*_groundPlane->material());

        _groundPlane->render();
    }
}

bool Scene::embeddedBackgroundAvailable(Camera *camera) const
{
    if (camera == nullptr)
        return false;

    View *view = camera->getCurrentView();
    return view != nullptr && view->view_details.has_background_color;
}

void Scene::renderSkybox(Camera *camera) const
{
    bool usingEmbeddedBg = !_overrideEmbeddedBackground && embeddedBackgroundAvailable(camera);

    _skyboxShader->getShader().use();

    Matrix4 skyView = Matrix4(Matrix3(camera->view()));
    _skyboxShader->setSkyView(skyView);

    _skyboxShader->setProjection(camera->perspectiveProjection());

    _skyboxShader->setSunDir(_dirLight.direction);
    _skyboxShader->setSunColor(_dirLight.color);
    _skyboxShader->setSunIntensity(usingEmbeddedBg ? 0.0f : _dirLight.intensity);

    _skyboxShader->setSkyColorHorizon(_skybox->horizonColor());
    _skyboxShader->setSkyColorZenith(_skybox->zenithColor());

    _skyboxShader->setSunTightness(_skybox->sunTightness());

    _skybox->render();
}

void Scene::renderLightmap() const
{
 /*   _shadowShader->getShader().use();

    _shadowMap->setLightDirection(_dirLight.direction);

    _shadowShader->setLightSpaceMatrix(_shadowMap->lightSpaceMatrix());

    for (uint32_t i = 0; i < _nModels; i++)
    {
        Model &model = _models[i];
        if (model.enabled())
        {
            _shadowShader->setModel(model.model());
            _models[i].render();
        }
    }

    if (_enableGround)
    {
        _shadowShader->setModel(_groundModel);
        _groundPlane->render();
    } */
}
