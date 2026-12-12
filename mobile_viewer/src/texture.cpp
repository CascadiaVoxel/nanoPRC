#include "texture.h"
#include <cstdio>
#include <vector>

/* The OpenGL wrapping for a stored texture wrapping mode. Clamp to border (2) is clamped to the edge and
   finished in the fragment shader, which does not depend on the GL border colour. */
static GLint
wrapModeToGl(uint32_t mode)
{
    switch (mode)
    {
    case 2:
    case 3:
    case 4:
        return GL_CLAMP_TO_EDGE;
    case 5:
        return GL_MIRRORED_REPEAT;
    default:
        return GL_REPEAT; /* 0 unknown, 1 repeat, and anything else */
    }
}

void Texture::retain()
{
    _refs++;
}

void Texture::release()
{
    if (!--_refs)
        delete this;
}

void Texture::load(const prc_api_texture &texture, bool isFontAtlas)
{
    if (!texture.data)
    {
        printf("  ERROR: texture.data is NULL!\n");
        return;
    }

    if (!_id)
        glGenTextures(1, &_id);

    while (glGetError() != GL_NO_ERROR);

    GLenum format, internalformat;
    switch (texture.num_channels)
    {
    default:
        printf("  ERROR: Invalid num_channels=%u\n", texture.num_channels);
        return;
    case 4:
        format = GL_RGBA;
        internalformat = GL_RGBA8;
        break;
    case 3:
        format = GL_RGB;
        internalformat = GL_RGB8;
        break;
    case 2:
        format = GL_RG;
        internalformat = GL_RG8;
        break;
    case 1:
        format = GL_RED;
        internalformat = GL_R8;
        break;
    }

    glBindTexture(GL_TEXTURE_2D, _id);

#if defined(__EMSCRIPTEN__)
    std::vector<unsigned char> rgbaBuffer;
    const unsigned char *uploadData = texture.data;

    if (texture.num_channels == 1)
    {
        size_t pixelCount = (size_t)texture.width * (size_t)texture.height;
        rgbaBuffer.resize(pixelCount * 4);
        if (isFontAtlas)
        {
            for (size_t i = 0; i < pixelCount; ++i)
            {
                rgbaBuffer[i * 4 + 0] = 255;
                rgbaBuffer[i * 4 + 1] = 255;
                rgbaBuffer[i * 4 + 2] = 255;
                rgbaBuffer[i * 4 + 3] = texture.data[i];
            }
        }
        else
        {
            for (size_t i = 0; i < pixelCount; ++i)
            {
                unsigned char v = texture.data[i];
                rgbaBuffer[i * 4 + 0] = v;
                rgbaBuffer[i * 4 + 1] = v;
                rgbaBuffer[i * 4 + 2] = v;
                rgbaBuffer[i * 4 + 3] = 255;
            }
        }
        format = GL_RGBA;
        internalformat = GL_RGBA8;
        uploadData = rgbaBuffer.data();
    }
#else
    const unsigned char *uploadData = texture.data;
    if (texture.num_channels == 1)
    {
        if (isFontAtlas)
        {
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_SWIZZLE_R, GL_ONE);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_SWIZZLE_G, GL_ONE);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_SWIZZLE_B, GL_ONE);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_SWIZZLE_A, GL_RED);
        }
        else
        {
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_SWIZZLE_R, GL_RED);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_SWIZZLE_G, GL_RED);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_SWIZZLE_B, GL_RED);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_SWIZZLE_A, GL_ONE);
        }
    }
#endif

    // Changed from glPixelStoref to glPixelStorei for OpenGL ES 3.0
    glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
    glTexImage2D(GL_TEXTURE_2D, 0, internalformat, texture.width, texture.height, 0, format, GL_UNSIGNED_BYTE, uploadData);

    GLenum error = glGetError();
    if (error != GL_NO_ERROR)
    {
        printf("  ERROR after glTexImage2D: 0x%x\n", error);
    }

    if (isFontAtlas)
    {
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    }
    else
    {
        /* The wrapping modes the file states (Table "Texture wrapping mode"): 0 unknown, 1 repeat,
           2 clamp to border, 3 clamp, 4 clamp to edge, 5 mirrored repeat. Unknown repeats. A clamp to border
           is clamped here, and the fragment shader shows the surface colour outside 0..1 (see borderU). */
        _wrapU = texture.wrap_u;
        _wrapV = texture.wrap_v;
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, wrapModeToGl(_wrapU));
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, wrapModeToGl(_wrapV));
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR_MIPMAP_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
        glGenerateMipmap(GL_TEXTURE_2D);
    }

    error = glGetError();
    if (error != GL_NO_ERROR)
    {
        printf("  ERROR after glGenerateMipmap: 0x%x\n", error);
    }

    glBindTexture(GL_TEXTURE_2D, 0);
}

Texture::~Texture()
{
    if (_id)
        glDeleteTextures(1, &_id);
}
