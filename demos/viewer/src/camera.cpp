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

#include <cmath>
#include <string.h>
#include <utility>
#include "camera.h"

static Quaternion matrixToQuaternion(const Matrix4 &m)
{
    // m.columns[col].{x,y,z} corresponds to row {0,1,2}, column {col}
    float m00 = m.columns[0].x, m01 = m.columns[1].x, m02 = m.columns[2].x;
    float m10 = m.columns[0].y, m11 = m.columns[1].y, m12 = m.columns[2].y;
    float m20 = m.columns[0].z, m21 = m.columns[1].z, m22 = m.columns[2].z;

    float trace = m00 + m11 + m22;
    Quaternion q;

    if (trace > 0.0f)
    {
        float s = 0.5f / std::sqrt(trace + 1.0f);
        q.w = 0.25f / s;
        q.x = (m21 - m12) * s;
        q.y = (m02 - m20) * s;
        q.z = (m10 - m01) * s;
    }
    else if (m00 > m11 && m00 > m22)
    {
        float s = 2.0f * std::sqrt(1.0f + m00 - m11 - m22);
        q.w = (m21 - m12) / s;
        q.x = 0.25f * s;
        q.y = (m01 + m10) / s;
        q.z = (m02 + m20) / s;
    }
    else if (m11 > m22)
    {
        float s = 2.0f * std::sqrt(1.0f + m11 - m00 - m22);
        q.w = (m02 - m20) / s;
        q.x = (m01 + m10) / s;
        q.y = 0.25f * s;
        q.z = (m12 + m21) / s;
    }
    else
    {
        float s = 2.0f * std::sqrt(1.0f + m22 - m00 - m11);
        q.w = (m10 - m01) / s;
        q.x = (m02 + m20) / s;
        q.y = (m12 + m21) / s;
        q.z = 0.25f * s;
    }

    return mutil::normalize(q);
}

static Quaternion safeSlerp(const Quaternion &a, const Quaternion &b, float t)
{
    Quaternion target = b;
    float d = mutil::dot(a, b);
    if (d < 0.0f)
    {
        target = -b;
        d = -d;
    }
    if (d > 0.9995f)
    {
        return mutil::normalize(a * (1.0f - t) + target * t);
    }
    float theta = std::acos(d);
    float sinTheta = std::sin(theta);
    float w0 = std::sin((1.0f - t) * theta) / sinTheta;
    float w1 = std::sin(t * theta) / sinTheta;
    return mutil::normalize(a * w0 + target * w1);
}

void Camera::update()
{
    Vector3 front3 = mutil::rotatevector(_orientation, Vector3(0.0f, 0.0f, 1.0f));
    Vector3 up3 = mutil::rotatevector(_orientation, Vector3(0.0f, 1.0f, 0.0f));

    _front = normalize(front3);
    _up = normalize(up3);
    _right = normalize(cross(_front, _up));
    _view = lookAt(_position, _position + _front, _up);
    _perspectiveProjection = perspective(mutil::radians(_fov), _aspect, _near, _far);

    if (_isOrthographic)
    {
        float right = _orthoSize * _aspect;
        float left = -right;
        float top = _orthoSize;
        float bottom = -top;
        float zNear = -_far;
        float zFar = _far;

        _projection = Matrix4(
            Vector4(2.0f / (right - left), 0.0f, 0.0f, 0.0f),
            Vector4(0.0f, 2.0f / (top - bottom), 0.0f, 0.0f),
            Vector4(0.0f, 0.0f, -2.0f / (zFar - zNear), 0.0f),
            Vector4(
                -(right + left) / (right - left),
                -(top + bottom) / (top - bottom),
                -(zFar + zNear) / (zFar - zNear),
                1.0f
            )
        );
    }
    else
    {
        _projection = _perspectiveProjection;
    }
}

double Camera::getCurrentViewCenterOrbitZ(void)
{
    if (_views == nullptr || _currentViewIndex >= _numViews)
    {
        return 0.0f;
    }
    return _views[_currentViewIndex].center_orbit_z;
}

Matrix4 Camera::getCurrentViewCameraMatrix(void)
{
    if (_views == nullptr || _currentViewIndex >= _numViews)
    {
        return Matrix4(1.0f);
    }
    return _views[_currentViewIndex].cam_pos;
}

void Camera::clearViews()
{
    if (_views != nullptr)
    {
        for (uint32_t i = 0; i < _numViews; i++)
        {
            delete[] _views[i].name;
            delete[] _views[i].view_details.external_name;
            delete[] _views[i].view_details.cross_sections;

            if (_views[i].view_details.node_array != nullptr)
            {
                for (uint32_t j = 0; j < _views[i].view_details.node_array_size; j++)
                {
                    delete[] _views[i].view_details.node_array[j].name;
                }
                delete[] _views[i].view_details.node_array;
            }
        }
        delete[] _views;
        _views = nullptr;
    }
    _numViews = 0;
}


void Camera::addView(double *in_matrix, double z_center, int index, char *name, prc_api_view *view_details)
{
    if (index < 0 || index >= _numViews)
    {
        return;
    }
    if (_views == nullptr)
    {
        _views = new View[_numViews];
    }
    if (_views == nullptr)
    {
        return;
    }
    _views[index].cam_pos.columns[0] = Vector4(in_matrix[0], in_matrix[1], in_matrix[2], 0);
    _views[index].cam_pos.columns[1] = Vector4(in_matrix[3], in_matrix[4], in_matrix[5], 0);
    _views[index].cam_pos.columns[2] = Vector4(in_matrix[6], in_matrix[7], in_matrix[8], 0);
    _views[index].cam_pos.columns[3] = Vector4(in_matrix[9], in_matrix[10], in_matrix[11], 1);
    _views[index].center_orbit_z = z_center;
    _views[index].name = new char[strlen(name) + 1];
    if (_views[index].name == nullptr)
    {
        return;
    }
    strcpy(_views[index].name, name);

    _views[index].position = Vector3(_views[index].cam_pos.columns[3].x, _views[index].cam_pos.columns[3].y, _views[index].cam_pos.columns[3].z);

    /* Compute pitch and yaw from the rotation portion of the matrix */
    double r31 = _views[index].cam_pos.columns[0].z;
    double pitch, yaw, roll;
    double temp;

    if (!(r31 == 1.0 || r31 == -1))
    {
        pitch = -asin(r31);
        temp = cos(pitch);
        yaw = atan2(_views[index].cam_pos.columns[1].z / temp, _views[index].cam_pos.columns[2].z / temp);
        roll = atan2(_views[index].cam_pos.columns[0].y / temp, _views[index].cam_pos.columns[0].x / temp);
    }
    else
    {
        roll = 0.0f;
        if (r31 == -1.0)
        {
            pitch = MUTIL_PI / 2.0f;
            yaw = atan2(_views[index].cam_pos.columns[1].x, _views[index].cam_pos.columns[2].x);
        }
        else
        {
            pitch = -MUTIL_PI / 2.0f;
            yaw = atan2(-_views[index].cam_pos.columns[1].x, -_views[index].cam_pos.columns[2].x);
        }
    }

    _views[index].pitch = mutil::degrees(pitch);
    _views[index].yaw = mutil::degrees(yaw);
    _views[index].roll = mutil::degrees(roll);
    _views[index].orientation = matrixToQuaternion(_views[index].cam_pos);
    Vector4 offset_vector = Vector4(0.0f, 0.0f, (float)z_center, 1.0f);
    Vector4 world_pivot = _views[index].cam_pos * offset_vector;
    _views[index].orbitCenter = Vector3(world_pivot.x, world_pivot.y, world_pivot.z);

    if (index == 0)
    {
        _modelWorldCenter = world_pivot;
    }

    /* Get all the details that exist in the PDF view information */
    if (view_details != NULL)
    {
        memcpy(&_views[index].view_details, view_details, sizeof(prc_api_view));

        /* Anything that is a reference we need to make a copy of */
        if (view_details->external_name != NULL)
        {
            _views[index].view_details.external_name = new char[strlen(view_details->external_name) + 1];
            if (_views[index].view_details.external_name != NULL)
            {
                strcpy(_views[index].view_details.external_name, view_details->external_name);
            }
        }

        if (view_details->num_cross_sections > 0 && view_details->cross_sections != NULL)
        {
            _views[index].view_details.cross_sections = new prc_api_cross_section[view_details->num_cross_sections];
            if (_views[index].view_details.cross_sections != NULL)
            {
                memcpy(_views[index].view_details.cross_sections, view_details->cross_sections, sizeof(prc_api_cross_section) * view_details->num_cross_sections);
            }
        }

        if (view_details->node_array_size > 0 && view_details->node_array != NULL)
        {
            _views[index].view_details.node_array = new prc_api_node_array[view_details->node_array_size];
            if (_views[index].view_details.node_array != NULL)
            {
                memcpy(_views[index].view_details.node_array, view_details->node_array, sizeof(prc_api_node_array) * view_details->node_array_size);

                /* These have names in them that also need to be copied */
                for (uint32_t i = 0; i < view_details->node_array_size; i++)
                {
                    if (view_details->node_array[i].name != NULL)
                    {
                        _views[index].view_details.node_array[i].name = new char[strlen(view_details->node_array[i].name) + 1];
                        if (_views[index].view_details.node_array[i].name != NULL)
                        {
                            strcpy(_views[index].view_details.node_array[i].name, view_details->node_array[i].name);
                        }
                    }
                }
            }
        }
    }
}

void Camera::upDateView(Product &product)
{
    if (_newViewIndex == _currentViewIndex)
    {
        return;
    }

    const View &v0 = _views[_currentViewIndex];
    const View &v1 = _views[_newViewIndex];

    Vector3 v0Forward = mutil::rotatevector(v0.orientation, Vector3(0.0f, 0.0f, 1.0f));
    Vector3 v1Forward = mutil::rotatevector(v1.orientation, Vector3(0.0f, 0.0f, 1.0f));
    float signedOffset0 = mutil::dot(v0.position - v0.orbitCenter, v0Forward);
    float signedOffset1 = mutil::dot(v1.position - v1.orbitCenter, v1Forward);
    float r0 = std::fabs(signedOffset0);
    float r1 = std::fabs(signedOffset1);

    if (_viewConvexStep == 0.0)
    {
        _productModel = product.model();
        _startFov = _fov;
        _startOrthoSize = _orthoSize;

        if (_hasTransitionTarget && _isOrthographic && !_targetIsOrthographic)
        {
            float halfTan = std::tan(mutil::radians(_targetFov) * 0.5f);
            float equivDist = (halfTan > 1e-5f) ? (_startOrthoSize / halfTan) : r1;
            float sign = (signedOffset0 != 0.0f) ? ((signedOffset0 > 0.0f) ? 1.0f : -1.0f)
                : ((signedOffset1 >= 0.0f) ? 1.0f : -1.0f);
            _startSignedOffset = sign * equivDist;
            _startFov = _targetFov;
            _fov = _targetFov;
            _isOrthographic = false;
        }
        else
        {
            _startSignedOffset = signedOffset0;
        }
    }

    _viewConvexStep += 1.0 / NUM_VIEW_STEPS;
    float t = static_cast<float>(_viewConvexStep);
    if (t > 1.0f)
    {
        t = 1.0f;
    }

    float smoothT = t * t * (3.0f - 2.0f * t);

    // 1. Spherical interpolation of camera orientation
    _orientation = safeSlerp(v0.orientation, v1.orientation, smoothT);

    // 2. Orbit around the interpolated target center with signed forward offset
    Vector3 pivot = v0.orbitCenter * (1.0f - smoothT) + v1.orbitCenter * smoothT;
    float signedOffset = _startSignedOffset * (1.0f - smoothT) + signedOffset1 * smoothT;

    if (_hasTransitionTarget)
    {
        _near = std::min(_near, _targetNear);
        _far = std::max(_far, _targetFar);
    }

    float targetOrthoSize = _hasExplicitOrthoSize
        ? _targetOrthoSize
        : (r1 * std::tan(mutil::radians(_hasTransitionTarget ? _targetFov : _fov) * 0.5f));

    if (_isOrthographic)
    {
        _orthoSize = _startOrthoSize * (1.0f - smoothT) + targetOrthoSize * smoothT;
    }
    else if (_hasTransitionTarget && _targetIsOrthographic)
    {
        // Perspective -> orthographic: ease FOV to match targetOrthoSize at distance r1
        // so the model keeps constant apparent size instead of shrinking into the distance
        float endFov = (r1 > 1e-4f)
            ? clamp(mutil::degrees(2.0f * std::atan(targetOrthoSize / r1)), 1.0f, 179.0f)
            : _startFov;
        _fov = _startFov * (1.0f - smoothT) + endFov * smoothT;
        _orthoSize = targetOrthoSize;
    }
    else if (_hasTransitionTarget)
    {
        // Perspective -> perspective
        _fov = _startFov * (1.0f - smoothT) + _targetFov * smoothT;
        _orthoSize = targetOrthoSize;
    }
    else
    {
        _orthoSize = targetOrthoSize;
    }

    Vector3 forward = mutil::rotatevector(_orientation, Vector3(0.0f, 0.0f, 1.0f));
    _position = pivot + forward * signedOffset;

    // 3. Smoothly reset any arcball rotation/scale applied to the root product
    Vector3 startScale(
        Vector3(_productModel.columns[0].x, _productModel.columns[0].y, _productModel.columns[0].z).length(),
        Vector3(_productModel.columns[1].x, _productModel.columns[1].y, _productModel.columns[1].z).length(),
        Vector3(_productModel.columns[2].x, _productModel.columns[2].y, _productModel.columns[2].z).length()
    );
    Matrix4 rotOnly = _productModel;
    if (startScale.x > 1e-6f) rotOnly.columns[0] /= startScale.x;
    if (startScale.y > 1e-6f) rotOnly.columns[1] /= startScale.y;
    if (startScale.z > 1e-6f) rotOnly.columns[2] /= startScale.z;

    Quaternion qModelStart = matrixToQuaternion(rotOnly);
    Quaternion qModelCurr = safeSlerp(qModelStart, Quaternion(), smoothT);

    Vector3 transStart(_productModel.columns[3].x, _productModel.columns[3].y, _productModel.columns[3].z);
    Vector3 transCurr = transStart * (1.0f - smoothT);
    Vector3 scaleCurr = startScale * (1.0f - smoothT) + Vector3(1.0f, 1.0f, 1.0f) * smoothT;

    Matrix4 modelMat = qModelCurr.torotation();
    modelMat.columns[0] *= scaleCurr.x;
    modelMat.columns[1] *= scaleCurr.y;
    modelMat.columns[2] *= scaleCurr.z;
    modelMat.columns[3] = Vector4(transCurr.x, transCurr.y, transCurr.z, 1.0f);
    product.setModel(modelMat);

    if (t >= 1.0f)
    {
        _viewConvexStep = 0.0;
        _currentViewIndex = _newViewIndex;
        _position = v1.position;
        _orientation = v1.orientation;
        _pitch = v1.pitch;
        _yaw = v1.yaw;
        _roll = v1.roll;
        _productModel = Matrix4(1.0f);
        _orthoSize = targetOrthoSize;
        if (_hasTransitionTarget)
        {
            _isOrthographic = _targetIsOrthographic;
            _fov = _targetFov;
            _near = _targetNear;
            _far = _targetFar;
            _hasTransitionTarget = false;
        }
        product.setModel(_productModel);
    }

    update();
}


/* Moves the camera, keeping the direction it looks in, to where the whole box is in view with a
   margin round it: along the view axis for a perspective view, and by the size of the view
   volume for an orthographic one. The box must be in the space the camera is in (the root
   product's model matrix is identity). Call update() afterwards. */
void Camera::fitToBounds(const Vector3 &boxMin, const Vector3 &boxMax)
{
    constexpr float kMargin = 1.1f;
    Vector3 center = (boxMin + boxMax) * 0.5f;
    float halfW = 0.0f, halfH = 0.0f, halfD = 0.0f;
    float aspect = (_aspect > 1e-5f) ? _aspect : 1.0f;
    float tanV = std::tan(mutil::radians(_fov) * 0.5f);
    float tanH = tanV * aspect;
    float depthNeeded = 0.0f; /* how far the camera must be from the centre, for the corners to fit the view */

    /* The camera's axes for its current orientation, which update() would give */
    Vector3 front = mutil::normalize(mutil::rotatevector(_orientation, Vector3(0.0f, 0.0f, 1.0f)));
    Vector3 up = mutil::normalize(mutil::rotatevector(_orientation, Vector3(0.0f, 1.0f, 0.0f)));
    Vector3 right = mutil::normalize(mutil::cross(front, up));

    for (int c = 0; c < 8; ++c)
    {
        Vector3 d((c & 1) ? boxMax.x : boxMin.x, (c & 2) ? boxMax.y : boxMin.y, (c & 4) ? boxMax.z : boxMin.z);
        d = d - center;
        halfW = std::max(halfW, std::fabs(mutil::dot(d, right)));
        halfH = std::max(halfH, std::fabs(mutil::dot(d, up)));
        halfD = std::max(halfD, std::fabs(mutil::dot(d, front)));
        depthNeeded = std::max(depthNeeded, std::max(std::fabs(mutil::dot(d, right)) / tanH, std::fabs(mutil::dot(d, up)) / tanV) * kMargin - mutil::dot(d, front));
    }

    float dist;

    if (_isOrthographic)
    {
        float half = std::max(std::max(halfH, halfW / aspect), 1e-4f) * kMargin;
        setOrthoSize(half);
        clearExplicitOrthoSize();
        dist = halfD * kMargin + 1e-3f;
    }
    else
    {
        dist = std::max(depthNeeded, halfD * 1.1f + 1e-3f);
        float nearestGap = dist - halfD;
        if (nearestGap < _near)
            _near = std::max(nearestGap * 0.5f, 1e-4f);
        if (dist + halfD > _far)
            _far = (dist + halfD) * 2.0f;
    }

    _position = center - front * dist;
    update();
}

void Camera::setView(int index)
{
    if (index < 0 || index >= (int)_numViews)
    {
        return;
    }
    _position = _views[index].position;
    _pitch = _views[index].pitch;
    _yaw = _views[index].yaw;
    _roll = _views[index].roll;
    _orientation = _views[index].orientation;
    _currentViewIndex = index;
    _newViewIndex = index;
    _viewConvexStep = 0.0;

    if (_hasExplicitOrthoSize)
    {
        _orthoSize = _targetOrthoSize;
    }
    else
    {
        float distToPivot = (_position - _views[index].orbitCenter).length();
        if (distToPivot > 0.001f)
        {
            _orthoSize = distToPivot * std::tan(mutil::radians(_fov) * 0.5f);
        }
    }

    update();
}

Camera::Camera(Camera &&other) noexcept
    : _views(nullptr), _numViews(0)
{
    *this = std::move(other);
}

Camera &Camera::operator=(Camera &&other) noexcept
{
    if (this != &other)
    {
        clearViews();

        _position = other._position;
        _pitch = other._pitch;
        _yaw = other._yaw;
        _roll = other._roll;
        _orientation = other._orientation;
        _productModel = other._productModel;
        _fov = other._fov;
        _near = other._near;
        _far = other._far;
        _aspect = other._aspect;
        _front = other._front;
        _up = other._up;
        _right = other._right;
        _view = other._view;
        _projection = other._projection;
        _perspectiveProjection = other._perspectiveProjection;
        _currentViewIndex = other._currentViewIndex;
        _newViewIndex = other._newViewIndex;
        _isOrthographic = other._isOrthographic;
        _orthoSize = other._orthoSize;

        _targetOrthoSize = other._targetOrthoSize;
        _hasExplicitOrthoSize = other._hasExplicitOrthoSize;
        _targetIsOrthographic = other._targetIsOrthographic;
        _targetFov = other._targetFov;
        _targetNear = other._targetNear;
        _targetFar = other._targetFar;
        _hasTransitionTarget = other._hasTransitionTarget;
        _startFov = other._startFov;
        _startOrthoSize = other._startOrthoSize;
        _startSignedOffset = other._startSignedOffset;

        _viewConvexStep = other._viewConvexStep;
        _modelWorldCenter = other._modelWorldCenter;
        _targetOrthoSize = other._targetOrthoSize;
        _hasExplicitOrthoSize = other._hasExplicitOrthoSize;

        _views = other._views;
        _numViews = other._numViews;
        other._views = nullptr;
        other._numViews = 0;
    }
    return *this;
}

Camera::Camera() : _pitch(0.0f), _yaw(0.0f), _roll(0.0f),
_fov(45.0f), _near(0.1f), _far(400.0f), _aspect(16.0f / 9.0f),
_views(nullptr), _numViews(0),
_currentViewIndex(0), _newViewIndex(0),
_isOrthographic(false), _orthoSize(10.0f),
_targetOrthoSize(10.0f), _hasExplicitOrthoSize(false),
_targetIsOrthographic(false), _targetFov(45.0f),
_targetNear(0.1f), _targetFar(400.0f), _hasTransitionTarget(false),
_startFov(45.0f), _startOrthoSize(10.0f), _startSignedOffset(0.0f),
_viewConvexStep(0.0), _modelWorldCenter(0.0f, 0.0f, 0.0f, 1.0f)
{
    _orientation = Quaternion();
    update();
}

Camera::~Camera()
{
    clearViews();
}
