#include <cmath> // for roundf()
#include <cstring> // for memcpy()
#include "MeshSprite.h"
#include "Texture.h"
#include "RenderCommand.h"
#include "tracy.h"

namespace ncine {

///////////////////////////////////////////////////////////
// CONSTRUCTORS and DESTRUCTOR
///////////////////////////////////////////////////////////

MeshSprite::MeshSprite()
    : MeshSprite(nullptr, nullptr, 0.0f, 0.0f)
{
}

MeshSprite::MeshSprite(SceneNode *parent, Texture *texture)
    : MeshSprite(parent, texture, 0.0f, 0.0f)
{
}

MeshSprite::MeshSprite(Texture *texture)
    : MeshSprite(nullptr, texture, 0.0f, 0.0f)
{
}

MeshSprite::MeshSprite(SceneNode *parent, Texture *texture, float xx, float yy)
    : BaseSprite(parent, texture, xx, yy),
      vertices_(16), vertexDataPointer_(nullptr), bytesPerVertex_(0), numVertices_(0),
      indices_(16), indexDataPointer_(nullptr), numIndices_(0)
{
	init();
}

MeshSprite::MeshSprite(SceneNode *parent, Texture *texture, const Vector2f &position)
    : MeshSprite(parent, texture, position.x, position.y)
{
}

MeshSprite::MeshSprite(Texture *texture, float xx, float yy)
    : MeshSprite(nullptr, texture, xx, yy)
{
}

MeshSprite::MeshSprite(Texture *texture, const Vector2f &position)
    : MeshSprite(nullptr, texture, position.x, position.y)
{
}

///////////////////////////////////////////////////////////
// PUBLIC FUNCTIONS
///////////////////////////////////////////////////////////

/*! \note If used directly, it requires a custom shader that understands the specified data format */
void MeshSprite::copyVertices(unsigned int numVertices, unsigned int bytesPerVertex, const void *vertexData)
{
	const unsigned int floatsPerVertex = bytesPerVertex / sizeof(float);
	vertices_.setSize(numVertices * floatsPerVertex);
	memcpy(vertices_.data(), vertexData, numVertices * bytesPerVertex);
	bytesPerVertex_ = bytesPerVertex;

	vertexDataPointer_ = vertices_.data();
	numVertices_ = numVertices;
	renderCommand_->geometry().setNumVertices(numVertices);
	renderCommand_->geometry().setNumElementsPerVertex(floatsPerVertex);
	renderCommand_->geometry().setHostVertexPointer(vertexDataPointer_);
}

void MeshSprite::copyVertices(unsigned int numVertices, const Vertex *vertices)
{
	ASSERT(texture_ != nullptr);
	copyVertices(numVertices, sizeof(Vertex), reinterpret_cast<const float *>(vertices));
}

void MeshSprite::copyVertices(unsigned int numVertices, const VertexNoTexture *vertices)
{
	ASSERT(texture_ == nullptr);
	copyVertices(numVertices, sizeof(VertexNoTexture), reinterpret_cast<const float *>(vertices));
}

void MeshSprite::copyVertices(const MeshSprite &meshSprite)
{
	copyVertices(meshSprite.numVertices_, meshSprite.bytesPerVertex_, meshSprite.vertexDataPointer_);
	width_ = meshSprite.width_;
	height_ = meshSprite.height_;
	texRect_ = meshSprite.texRect_;
	flippedX_ = meshSprite.flippedX_;
	flippedY_ = meshSprite.flippedY_;

	dirtyBits_.set(DirtyBitPositions::SizeBit);
	dirtyBits_.set(DirtyBitPositions::AabbBit);
	dirtyBits_.set(DirtyBitPositions::TextureBit);
}

/*! \note If used directly, it requires a custom shader that understands the specified data format. */
void MeshSprite::setVertices(unsigned int numVertices, unsigned int bytesPerVertex, const void *vertexData)
{
	const unsigned int floatsPerVertex = bytesPerVertex / sizeof(float);
	vertices_.clear();
	bytesPerVertex_ = bytesPerVertex;

	vertexDataPointer_ = reinterpret_cast<const float *>(vertexData);
	numVertices_ = numVertices;
	renderCommand_->geometry().setNumVertices(numVertices);
	renderCommand_->geometry().setNumElementsPerVertex(floatsPerVertex);
	renderCommand_->geometry().setHostVertexPointer(vertexDataPointer_);
}

void MeshSprite::setVertices(unsigned int numVertices, const Vertex *vertices)
{
	ASSERT(texture_ != nullptr);
	setVertices(numVertices, sizeof(Vertex), reinterpret_cast<const void *>(vertices));
}

void MeshSprite::setVertices(unsigned int numVertices, const VertexNoTexture *vertices)
{
	ASSERT(texture_ == nullptr);
	setVertices(numVertices, sizeof(VertexNoTexture), reinterpret_cast<const void *>(vertices));
}

void MeshSprite::setVertices(const MeshSprite &meshSprite)
{
	setVertices(meshSprite.numVertices_, meshSprite.bytesPerVertex_, meshSprite.vertexDataPointer_);
	width_ = meshSprite.width_;
	height_ = meshSprite.height_;

	dirtyBits_.set(DirtyBitPositions::SizeBit);
	dirtyBits_.set(DirtyBitPositions::AabbBit);
}

float *MeshSprite::emplaceVertices(unsigned int numElements, unsigned int bytesPerVertex)
{
	if (numElements == 0 || bytesPerVertex == 0)
		return nullptr;

	const unsigned int floatsPerVertex = bytesPerVertex / sizeof(float);
	const unsigned int numVertices = numElements / floatsPerVertex;
	vertices_.clear();
	vertices_.setSize(numElements);
	bytesPerVertex_ = bytesPerVertex;

	vertexDataPointer_ = vertices_.data();
	numVertices_ = numVertices;
	renderCommand_->geometry().setNumVertices(numVertices);
	renderCommand_->geometry().setNumElementsPerVertex(floatsPerVertex);
	renderCommand_->geometry().setHostVertexPointer(vertexDataPointer_);

	return vertices_.data();
}

float *MeshSprite::emplaceVertices(unsigned int numElements)
{
	const unsigned int bytesPerVertex = texture_ ? sizeof(Vertex) : sizeof(VertexNoTexture);
	return emplaceVertices(numElements, bytesPerVertex);
}

void MeshSprite::createVerticesFromTexels(unsigned int numVertices, const Vector2f *points, TextureCutMode cutMode)
{
	FATAL_ASSERT(numVertices >= 3);

	const unsigned int numFloats = texture_ ? VertexFloats : VertexNoTextureFloats;
	vertices_.setSize(numVertices * numFloats);
	bytesPerVertex_ = texture_ ? sizeof(Vertex) : sizeof(VertexNoTexture);
	Vector2f min(0.0f, 0.0f);

	// The extents of the (possibly flipped) texture rectangle are not signed
	const float rectWidth = static_cast<float>(texRect_.w < 0 ? -texRect_.w : texRect_.w);
	const float rectHeight = static_cast<float>(texRect_.h < 0 ? -texRect_.h : texRect_.h);
	const bool hasRect = (rectWidth > 0.0f && rectHeight > 0.0f);

	// Without a texture rectangle there is nothing to resize to, so the points bounding box is used
	if (cutMode == TextureCutMode::CROP || hasRect == false)
	{
		min = points[0];
		Vector2f max(min);
		for (unsigned int i = 1; i < numVertices; i++)
		{
			if (points[i].x > max.x)
				max.x = points[i].x;
			else if (points[i].x < min.x)
				min.x = points[i].x;

			if (points[i].y > max.y)
				max.y = points[i].y;
			else if (points[i].y < min.y)
				min.y = points[i].y;
		}

		width_ = max.x - min.x;
		height_ = max.y - min.y;
	}
	else
	{
		width_ = rectWidth;
		height_ = rectHeight;
	}

	// Degenerate bounding box, like a single point or collinear points on an axis
	if (width_ <= 0.0f)
		width_ = 1.0f;
	if (height_ <= 0.0f)
		height_ = 1.0f;

	const float uvWidth = hasRect ? rectWidth : width_;
	const float uvHeight = hasRect ? rectHeight : height_;

	const float halfWidth = width_ * 0.5f;
	const float halfHeight = height_ * 0.5f;

	for (unsigned int i = 0; i < numVertices; i++)
	{
		if (texture_)
		{
			Vertex &v = reinterpret_cast<Vertex &>(vertices_[i * VertexFloats]);
			v.x = (points[i].x - min.x - halfWidth) / width_; // from -0.5 to 0.5
			v.y = (points[i].y - min.y - halfHeight) / height_; // from -0.5 to 0.5
			// Points are expressed in texels relative to the texture rectangle origin
			v.u = points[i].x / uvWidth;
			v.v = (uvHeight - points[i].y) / uvHeight; // flipped
		}
		else
		{
			VertexNoTexture &v = reinterpret_cast<VertexNoTexture &>(vertices_[i * VertexNoTextureFloats]);
			v.x = (points[i].x - min.x - halfWidth) / width_; // from -0.5 to 0.5
			v.y = (points[i].y - min.y - halfHeight) / height_; // from -0.5 to 0.5
		}
	}

	vertexDataPointer_ = vertices_.data();
	numVertices_ = numVertices;
	renderCommand_->geometry().setNumVertices(numVertices);
	renderCommand_->geometry().setNumElementsPerVertex(numFloats);
	renderCommand_->geometry().setHostVertexPointer(vertexDataPointer_);

	dirtyBits_.set(DirtyBitPositions::SizeBit);
	dirtyBits_.set(DirtyBitPositions::AabbBit);
}

void MeshSprite::createVerticesFromTexels(unsigned int numVertices, const Vector2f *points)
{
	createVerticesFromTexels(numVertices, points, TextureCutMode::RESIZE);
}

void MeshSprite::copyIndices(unsigned int numIndices, const unsigned short *indices)
{
	indices_.setSize(numIndices);
	memcpy(indices_.data(), indices, numIndices * sizeof(unsigned short));

	indexDataPointer_ = indices_.data();
	numIndices_ = numIndices;
	renderCommand_->geometry().setNumIndices(numIndices_);
	renderCommand_->geometry().setHostIndexPointer(indexDataPointer_);
}

void MeshSprite::copyIndices(const MeshSprite &meshSprite)
{
	copyIndices(meshSprite.numIndices_, meshSprite.indexDataPointer_);
}

void MeshSprite::setIndices(unsigned int numIndices, const unsigned short *indices)
{
	indices_.clear();

	indexDataPointer_ = indices;
	numIndices_ = numIndices;
	renderCommand_->geometry().setNumIndices(numIndices_);
	renderCommand_->geometry().setHostIndexPointer(indexDataPointer_);
}

void MeshSprite::setIndices(const MeshSprite &meshSprite)
{
	setIndices(meshSprite.numIndices_, meshSprite.indexDataPointer_);
}

unsigned short *MeshSprite::emplaceIndices(unsigned int numIndices)
{
	if (numIndices == 0)
		return nullptr;

	indices_.clear();
	indices_.setSize(numIndices);

	indexDataPointer_ = indices_.data();
	numIndices_ = numIndices;
	renderCommand_->geometry().setNumIndices(numIndices_);
	renderCommand_->geometry().setHostIndexPointer(indexDataPointer_);

	return indices_.data();
}

bool MeshSprite::draw(RenderQueue &renderQueue)
{
	// Early-out if there are no vertices, as the indices could still be referencing them
	if (numVertices_ == 0)
		return false;

	return DrawableNode::draw(renderQueue);
}

///////////////////////////////////////////////////////////
// PROTECTED FUNCTIONS
///////////////////////////////////////////////////////////

MeshSprite::MeshSprite(const MeshSprite &other)
    : BaseSprite(other)
{
	init();
	setTexRect(other.texRect_);
	copyVertices(other.numVertices_, other.bytesPerVertex_, other.vertexDataPointer_);
	copyIndices(other.numIndices_, other.indexDataPointer_);
}

///////////////////////////////////////////////////////////
// PRIVATE FUNCTIONS
///////////////////////////////////////////////////////////

void MeshSprite::init()
{
	ZoneScoped;
	if (texture_ && texture_->name() != nullptr)
	{
		// When Tracy is disabled the statement body is empty and braces are needed
		ZoneText(texture_->name(), nctl::strnlen(texture_->name(), Object::MaxNameLength));
	}

	type_ = ObjectType::MESH_SPRITE;
	renderCommand_->setType(RenderCommand::CommandTypes::MESH_SPRITE);

	const Material::ShaderProgramType shaderProgramType = [](Texture *texture)
	{
		if (texture)
			return (texture->numChannels() >= 3) ? Material::ShaderProgramType::MESH_SPRITE
			                                     : Material::ShaderProgramType::MESH_SPRITE_GRAY;
		else
			return Material::ShaderProgramType::MESH_SPRITE_NO_TEXTURE;
	}(texture_);
	renderCommand_->material().setShaderProgramType(shaderProgramType);

	shaderHasChanged();
	renderCommand_->geometry().setPrimitiveType(GL_TRIANGLE_STRIP);
	renderCommand_->geometry().setNumElementsPerVertex(texture_ ? VertexFloats : VertexNoTextureFloats);
	renderCommand_->geometry().setHostVertexPointer(vertexDataPointer_);

	if (texture_)
		setTexRect(Recti(0, 0, texture_->width(), texture_->height()));
}

void MeshSprite::shaderHasChanged()
{
	BaseSprite::shaderHasChanged();
	renderCommand_->material().setDefaultAttributesParameters();
}

void MeshSprite::textureHasChanged(Texture *newTexture)
{
	if (renderCommand_->material().shaderProgramType() != Material::ShaderProgramType::CUSTOM)
	{
		// Switching between a texture and no texture changes the vertex format: the current vertices are discarded
		if ((texture_ != nullptr) != (newTexture != nullptr))
		{
			vertices_.clear();
			vertexDataPointer_ = nullptr;
			numVertices_ = 0;
			bytesPerVertex_ = (newTexture != nullptr) ? sizeof(Vertex) : sizeof(VertexNoTexture);
			renderCommand_->geometry().setNumVertices(0);
			renderCommand_->geometry().setHostVertexPointer(nullptr);
		}

		const Material::ShaderProgramType shaderProgramType = [](Texture *texture)
		{
			if (texture)
				return (texture->numChannels() >= 3) ? Material::ShaderProgramType::MESH_SPRITE
				                                     : Material::ShaderProgramType::MESH_SPRITE_GRAY;
			else
				return Material::ShaderProgramType::MESH_SPRITE_NO_TEXTURE;
		}(newTexture);
		const bool hasChanged = renderCommand_->material().setShaderProgramType(shaderProgramType);
		if (hasChanged)
			shaderHasChanged();

		renderCommand_->geometry().setNumElementsPerVertex(newTexture ? VertexFloats : VertexNoTextureFloats);
	}

	if (texture_ && newTexture && texture_ != newTexture)
	{
		Recti texRect = unflippedTexRect();
		texRect.x = static_cast<int>(roundf((texRect.x / static_cast<float>(texture_->width())) * static_cast<float>(newTexture->width())));
		texRect.y = static_cast<int>(roundf((texRect.y / static_cast<float>(texture_->height())) * static_cast<float>(newTexture->height())));
		texRect.w = static_cast<int>(roundf((texRect.w / static_cast<float>(texture_->width())) * static_cast<float>(newTexture->width())));
		texRect.h = static_cast<int>(roundf((texRect.h / static_cast<float>(texture_->height())) * static_cast<float>(newTexture->height())));
		setTexRect(texRect); // it also sets width_ and height_
	}
	else if (newTexture != nullptr)
	{
		// Assigning a texture where there wasn't any or reassigning the same texture (that might have changed size)
		setTexRect(Recti(0, 0, newTexture->width(), newTexture->height()));
	}
}

}
