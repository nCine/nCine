#include <cmath> // for roundf() and isfinite()
#include "BaseSprite.h"
#include "Texture.h"
#include "RenderCommand.h"
#include "tracy.h"

namespace ncine {

namespace {

/// Rounds a value to the nearest integer and clamps it to the range of an unsigned 16-bit integer
uint32_t packUint16(float value)
{
	// The negated comparison also catches NaN
	if ((value > 0.0f) == false)
		return 0;
	if (value >= 65535.0f)
		return 0xffff;
	return static_cast<uint32_t>(roundf(value));
}

/// Converts a value to a 16-bit unsigned normalized integer, keeping only the lowest 16 bits
uint32_t packUnorm16(float value)
{
	if (std::isfinite(value) == false)
		return 0;

	// Converting through a signed integer is well defined for negative values too
	const int64_t fixedPoint = static_cast<int64_t>(value * 65535.0f + 0.5f);
	return static_cast<uint32_t>(fixedPoint) & 0xffff;
}

}

///////////////////////////////////////////////////////////
// CONSTRUCTORS and DESTRUCTOR
///////////////////////////////////////////////////////////

BaseSprite::BaseSprite(SceneNode *parent, Texture *texture, float xx, float yy)
    : DrawableNode(parent, xx, yy), texture_(texture), texRect_(0, 0, 0, 0),
      flippedX_(false), flippedY_(false), instanceBlock_(nullptr)
{
	renderCommand_->material().setBlendingEnabled(true);
}

BaseSprite::BaseSprite(SceneNode *parent, Texture *texture, const Vector2f &position)
    : BaseSprite(parent, texture, position.x, position.y)
{
}

///////////////////////////////////////////////////////////
// PUBLIC FUNCTIONS
///////////////////////////////////////////////////////////

/*! \note The size is uploaded to the shader as two 16-bit unsigned integers. */
void BaseSprite::setSize(float width, float height)
{
	width_ = width;
	height_ = height;
	// Recompute the anchor point from its fraction and the new size
	updateAnchorPoint();
	dirtyBits_.set(DirtyBitPositions::SizeBit);
	dirtyBits_.set(DirtyBitPositions::AabbBit);
}

/*! \note If you set a texture that is already assigned, this method would be equivalent to `resetTexture()` */
void BaseSprite::setTexture(Texture *texture)
{
	// Allow self-assignment to take into account the case where the texture stays the same but it loads new data
	textureHasChanged(texture);
	texture_ = texture;
	dirtyBits_.set(DirtyBitPositions::TextureBit);
}

/*! \note Use this method when the content of the currently assigned texture changes */
void BaseSprite::resetTexture()
{
	textureHasChanged(texture_);
	dirtyBits_.set(DirtyBitPositions::TextureBit);
}

void BaseSprite::setTexRect(const Recti &rect)
{
	texRect_ = rect;

	// A rectangle with negative extents is normalized, so that the flipping always depends only on the flipped flags
	if (texRect_.w < 0)
	{
		texRect_.x += texRect_.w;
		texRect_.w *= -1;
	}
	if (texRect_.h < 0)
	{
		texRect_.y += texRect_.h;
		texRect_.h *= -1;
	}

	setSize(static_cast<float>(texRect_.w), static_cast<float>(texRect_.h));

	if (flippedX_)
	{
		texRect_.x += texRect_.w;
		texRect_.w *= -1;
	}

	if (flippedY_)
	{
		texRect_.y += texRect_.h;
		texRect_.h *= -1;
	}

	dirtyBits_.set(DirtyBitPositions::TextureBit);
}

void BaseSprite::setFlippedX(bool flippedX)
{
	if (flippedX_ != flippedX)
	{
		texRect_.x += texRect_.w;
		texRect_.w *= -1;
		flippedX_ = flippedX;

		dirtyBits_.set(DirtyBitPositions::TextureBit);
	}
}

void BaseSprite::setFlippedY(bool flippedY)
{
	if (flippedY_ != flippedY)
	{
		texRect_.y += texRect_.h;
		texRect_.h *= -1;
		flippedY_ = flippedY;

		dirtyBits_.set(DirtyBitPositions::TextureBit);
	}
}

///////////////////////////////////////////////////////////
// PROTECTED FUNCTIONS
///////////////////////////////////////////////////////////

BaseSprite::BaseSprite(const BaseSprite &other)
    : DrawableNode(other), texture_(other.texture_), texRect_(other.texRect_),
      flippedX_(other.flippedX_), flippedY_(other.flippedY_), instanceBlock_(nullptr)
{
}

Recti BaseSprite::unflippedTexRect() const
{
	Recti rect = texRect_;

	if (flippedX_)
	{
		rect.x += rect.w;
		rect.w *= -1;
	}

	if (flippedY_)
	{
		rect.y += rect.h;
		rect.h *= -1;
	}

	return rect;
}

///////////////////////////////////////////////////////////
// PRIVATE FUNCTIONS
///////////////////////////////////////////////////////////

void BaseSprite::shaderHasChanged()
{
	renderCommand_->material().reserveUniformsDataMemory();
	instanceBlock_ = renderCommand_->material().uniformBlock(Material::InstanceBlockName);
	GLUniformCache *textureUniform = renderCommand_->material().uniform(Material::TextureUniformName);
	if (textureUniform && textureUniform->intValue(0) != 0)
		textureUniform->setIntValue(0); // GL_TEXTURE0

	dirtyBits_.set(DirtyBitPositions::TransformationBit);
	dirtyBits_.set(DirtyBitPositions::ColorBit);
	dirtyBits_.set(DirtyBitPositions::SizeBit);
	dirtyBits_.set(DirtyBitPositions::TextureBit);
}

void BaseSprite::updateRenderCommand()
{
	ZoneScoped;

	if (dirtyBits_.test(DirtyBitPositions::TransformationUploadBit))
		renderCommand_->setTransformation(worldMatrix_);

	if (dirtyBits_.test(DirtyBitPositions::ColorUploadBit))
	{
		GLUniformCache *colorUniform = (instanceBlock_ != nullptr) ? instanceBlock_->uniform(Material::ColorUniformName) : nullptr;
		if (colorUniform)
		{
			const bool setAsUint = colorUniform->setUintValue(absColor_.abgr());
			if (setAsUint == false)
				colorUniform->setFloatVector(Colorf(absColor()).data());
		}
	}
	if (dirtyBits_.test(DirtyBitPositions::SizeBit))
	{
		GLUniformCache *spriteSizeUniform = (instanceBlock_ != nullptr) ? instanceBlock_->uniform(Material::SpriteSizeUniformName) : nullptr;
		if (spriteSizeUniform)
		{
			const uint32_t packedSize = packUint16(width_) | (packUint16(height_) << 16);
			const bool setAsUint = spriteSizeUniform->setUintValue(packedSize);

			if (setAsUint == false)
				spriteSizeUniform->setFloatValue(width_, height_);
		}
		dirtyBits_.reset(DirtyBitPositions::SizeBit);
	}

	if (dirtyBits_.test(DirtyBitPositions::TextureBit))
	{
		if (texture_)
		{
			renderCommand_->material().setTexture(*texture_);

			bool setAsUint = false;
			GLUniformCache *uvEndpointsUUniform = (instanceBlock_ != nullptr) ? instanceBlock_->uniform(Material::UvEndpointsUUniformName) : nullptr;
			GLUniformCache *uvEndpointsVUniform = (instanceBlock_ != nullptr) ? instanceBlock_->uniform(Material::UvEndpointsVUniformName) : nullptr;
			if (uvEndpointsUUniform && uvEndpointsVUniform)
			{
				const Vector2i texSize = texture_->size();
				const float u0 = texRect_.x / float(texSize.x);
				const float u1 = (texRect_.x + texRect_.w) / float(texSize.x);
				const float v0 = texRect_.y / float(texSize.y);
				const float v1 = (texRect_.y + texRect_.h) / float(texSize.y);

				const uint32_t uvEndpointsU = packUnorm16(u0) | (packUnorm16(u1) << 16);
				const uint32_t uvEndpointsV = packUnorm16(v0) | (packUnorm16(v1) << 16);

				setAsUint = uvEndpointsUUniform->setUintValue(uvEndpointsU);
				setAsUint &= uvEndpointsVUniform->setUintValue(uvEndpointsV);
			}

			if (setAsUint == false)
			{
				GLUniformCache *texRectUniform = (instanceBlock_ != nullptr) ? instanceBlock_->uniform(Material::TexRectUniformName) : nullptr;
				if (texRectUniform)
				{
					const Vector2i texSize = texture_->size();
					const float texScaleX = texRect_.w / float(texSize.x);
					const float texBiasX = texRect_.x / float(texSize.x);
					const float texScaleY = texRect_.h / float(texSize.y);
					const float texBiasY = texRect_.y / float(texSize.y);

					texRectUniform->setFloatValue(texScaleX, texBiasX, texScaleY, texBiasY);
				}
			}
		}
		else
			renderCommand_->material().setTexture(nullptr);

		dirtyBits_.reset(DirtyBitPositions::TextureBit);
	}
}

}
