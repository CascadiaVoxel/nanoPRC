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

#ifndef _TEXTURE_H_
#define _TEXTURE_H_

#include <glad/glad.h>

#include <prc_api.h>

class Texture
{
public:
    constexpr GLuint id() const { return _id; }

    /** True if the file says ClampToBorder (wrapping value 2) along u or v: outside 0..1 the surface
        shows its own colour, not the image. The shader does that; the texture itself is clamped. */
    constexpr bool borderU() const { return _wrapU == 2; }
    constexpr bool borderV() const { return _wrapV == 2; }

    void retain();
    void release();

    void load(const prc_api_texture &texture, bool isFontAtlas = false);

    constexpr Texture() : _id(0), _refs(0), _wrapU(0), _wrapV(0) {}
    ~Texture();

private:
    GLuint _id;
    size_t _refs;
    uint32_t _wrapU;
    uint32_t _wrapV;
};

#endif // _TEXTURE_H_
