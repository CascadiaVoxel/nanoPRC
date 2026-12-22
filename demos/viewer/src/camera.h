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

#ifndef _CAMERA_H_
#define _CAMERA_H_

#include <mutil/mutil.h>
#include "product.h"

#define NUM_VIEW_STEPS 100.0

using namespace mutil;

constexpr Vector3 kWorldUp = {0.0f, 1.0f, 0.0f};

typedef struct View_s View;
struct View_s
{
    Matrix4 cam_pos;
    double center_orbit_z = 0.0;
    char *name = nullptr;
    Vector3 position;
    float pitch = 0.0f, yaw = 0.0f, roll = 0.0f;
    Quaternion orientation;
    Vector3 orbitCenter;
    prc_api_view view_details = {}; // Zero-initializes all nested pointers
};

class Camera
{
public:
    constexpr const Vector3 &position() const { return _position; }
    constexpr const float &pitch() const { return _pitch; }
    constexpr const float &yaw() const { return _yaw; }

    constexpr const float &fov() const { return _fov; }
    constexpr const float &near() const { return _near; }
    constexpr const float &far() const { return _far; }
    constexpr const float &aspect() const { return _aspect; }

    constexpr const Vector3 &front() const { return _front; }
    constexpr const Vector3 &up() const { return _up; }
    constexpr const Vector3 &right() const { return _right; }

    constexpr const Matrix4 &view() const { return _view; }
    constexpr const Matrix4 &projection() const { return _projection; }

    constexpr void setPosition(const Vector3 &position) { _position = position; }
    constexpr void setPitch(float pitch) { _pitch = pitch; }
    constexpr void setYaw(float yaw) { _yaw = yaw; }

    constexpr void setFov(float fov) { _fov = fov; }
    constexpr void setNear(float near) { _near = near; }
    constexpr void setFar(float far) { _far = far; }
    constexpr void setAspect(float aspect) { _aspect = aspect; }

    constexpr void setNumViews(uint32_t numViews) { _numViews = numViews; }
    constexpr uint32_t &getNumViews() { return _numViews; }
    constexpr char *getViewName(int index) { return _views[index].name; }
    constexpr View *getCurrentView()
    {
        if (_views == nullptr || _currentViewIndex >= _numViews)
            return nullptr;
        return &_views[_currentViewIndex];
    }

    double getViewCenterOrbitZ(uint32_t index) const
    {
        if (_views == nullptr || index >= _numViews)
            return 0.0;
        return _views[index].center_orbit_z;
    }

    Matrix4 getViewCameraMatrix(uint32_t index) const
    {
        if (_views == nullptr || index >= _numViews)
            return Matrix4(1.0f);
        return _views[index].cam_pos;
    }

    constexpr void setOrthoSize(float size) { _orthoSize = size; _targetOrthoSize = size; }
    constexpr void setTargetOrthoSize(float size) { _targetOrthoSize = size; _hasExplicitOrthoSize = true; }
    constexpr void clearExplicitOrthoSize() { _hasExplicitOrthoSize = false; }
    constexpr float orthoSize() const { return _orthoSize; }

    void setTransitionTarget(bool targetOrtho, float targetOrthoSize, float targetFov, float targetNear, float targetFar)
    {
        _targetIsOrthographic = targetOrtho;
        _targetOrthoSize = targetOrthoSize;
        _hasExplicitOrthoSize = targetOrtho;
        _targetFov = targetFov;
        _targetNear = targetNear;
        _targetFar = targetFar;
        _hasTransitionTarget = true;
        _viewConvexStep = 0.0;
    }

    void update();
    void clearViews();
    void addView(double *in_matrix, double z_center, int index, char *name, prc_api_view *view_details);
    void setView(int index);
    double getCurrentViewCenterOrbitZ(void);
    Matrix4 getCurrentViewCameraMatrix(void);
    void upDateView(Product &product);
    void fitToBounds(const Vector3 &boxMin, const Vector3 &boxMax);

    constexpr void setNewViewIndex(uint32_t index) { _newViewIndex = index; }
    constexpr void setCurrentViewIndex(uint32_t index) { _currentViewIndex = index; }
    constexpr uint32_t getCurrentViewIndex() const { return _currentViewIndex; }
    constexpr uint32_t getNewViewIndex() const { return _newViewIndex; }
    uint8_t hasPDFProjection(uint32_t index) { return _views[index].view_details.has_projection; }
    bool hasPDFCrossSections(uint32_t index) { return _views[index].view_details.num_cross_sections > 0; }
    prc_api_projection getPDFProjection(uint32_t index) { return _views[index].view_details.projection; }
    const std::vector<prc_api_cross_section> getPDFCrossSections(uint32_t index)
    {
        std::vector<prc_api_cross_section> cross_sections;
        if (_views[index].view_details.num_cross_sections > 0 && _views[index].view_details.cross_sections != nullptr)
        {
            for (uint32_t i = 0; i < _views[index].view_details.num_cross_sections; i++)
            {
                cross_sections.push_back(_views[index].view_details.cross_sections[i]);
            }
        }
        return cross_sections;
    }

    bool &isOrthographic() { return _isOrthographic; }
    const bool &isOrthographic() const { return _isOrthographic; }
    constexpr const Matrix4 &perspectiveProjection() const { return _perspectiveProjection; }

    Vector3 getCurrentOrbitCenter() const
    {
        if (_views != nullptr && _currentViewIndex < _numViews)
            return _views[_currentViewIndex].orbitCenter;
        return Vector3(_modelWorldCenter.x, _modelWorldCenter.y, _modelWorldCenter.z);
    }

    Camera();
    ~Camera();
    Camera(Camera &&other) noexcept;
    Camera &operator=(Camera &&other) noexcept;

    Camera(const Camera &) = delete;
    Camera &operator=(const Camera &) = delete;

private:
    Vector3 _position;
    float _pitch, _yaw, _roll;
    Quaternion _orientation;

    Matrix4 _productModel;

    float _fov, _near, _far;
    float _aspect;

    Vector3 _front, _up, _right;
    Matrix4 _view, _projection;
    Matrix4 _perspectiveProjection;

    View *_views;
    uint32_t _numViews;
    uint32_t _currentViewIndex;
    uint32_t _newViewIndex;

    bool _isOrthographic;
    float _orthoSize; // Half-height of the orthographic view volume
    float _targetOrthoSize;
    bool _hasExplicitOrthoSize;

    bool _targetIsOrthographic;
    float _targetFov;
    float _targetNear;
    float _targetFar;
    bool _hasTransitionTarget;
    float _startFov;
    float _startOrthoSize;
    float _startSignedOffset;

    double _viewConvexStep;
    Vector4 _modelWorldCenter; /* This is what we will rotate the camera about */
};

#endif // _CAMERA_H_
