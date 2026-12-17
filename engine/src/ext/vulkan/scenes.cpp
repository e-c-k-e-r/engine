#if UF_USE_VULKAN
#include <uf/ext/vulkan/vulkan.h>
#include "backend.h"
#include <uf/engine/graph/graph.h>
#include <uf/utils/camera/camera.h>
#include <uf/engine/ext.h>
#include <cstring>
#include <mutex>

// a scene's GPU arrays (what its graph's draws read): the renderer's, made with it, freed a tick after it is let go (the frames in flight done with them)
namespace {
	constexpr size_t ARRAYS = (size_t) uf::renderer::SceneArray::COUNT;
	struct Scene {
		bool live = false;
		ext::vulkan::Buffer arrays[ARRAYS];
		uf::stl::vector<uf::renderer::TextureId> flat, cubes; // its images (setImages)
		int32_t skyPlace = -1;
		uf::stl::vector<uint8_t> traced[3]; // its INSTANCES, OBJECTS and MATERIALS as last sent, what its TLAS is made of (with ray tracing on)
		uint64_t tracedVersion = 0;
		size_t sent[ARRAYS] = {}; // the bytes each was last sent
		uint64_t versions[ARRAYS] = {}; // one more each time one is sent (LIGHTS, with ray tracing on: each time what it holds differs)
		uf::stl::vector<uint8_t> lights; // (what that is told by)
		ext::vulkan::Texture3D noise; // (its view's: an alias, see setSceneNoise)
		ext::vulkan::Buffer settings; // (its view's uniforms, the deferred pass's: an alias, see setSceneSettings)
	};
	std::mutex scenesMutex;
	uf::stl::vector<Scene> scenes( 1 ); // [0]: none
	uf::stl::vector<uf::renderer::SceneId> unused;
	struct Retired { ext::vulkan::Buffer arrays[ARRAYS]; uint8_t ticks = 1; };
	uf::stl::vector<Retired> retired;
	ext::vulkan::Buffer none; // (what a scene that is not there has: nothing bound reads it)
	int tracedOf( uf::renderer::SceneArray array ) {
		using A = uf::renderer::SceneArray;
		if ( !ext::vulkan::canTrace() ) return -1; // (kept while rays are not traced too: a bake may trace them)
		return array == A::INSTANCES ? 0 : array == A::OBJECTS ? 1 : array == A::MATERIALS ? 2 : -1;
	}

	// an id is its slot and the slot's generation (one more each time a scene there is let go): an id of one let go is no other's
	constexpr uint32_t SLOT_BITS = 20, SLOT_MASK = ( 1u << SLOT_BITS ) - 1;
	uf::stl::vector<uint32_t> generations( 1, 1 );
	Scene* sceneOf( uf::renderer::SceneId id ) {
		const uint32_t slot = id & SLOT_MASK;
		return slot && slot < ::scenes.size() && ::scenes[slot].live && ::generations[slot] == ( id >> SLOT_BITS ) ? &::scenes[slot] : NULL;
	}
	// what each is made as: the camera and the time are uniforms, the rest storage buffers of a first few elements
	void make( ext::vulkan::Buffer& buffer, uf::renderer::SceneArray array ) {
		using A = uf::renderer::SceneArray;
		const size_t elements = uf::graph::initialBufferElements;
		size_t bytes = 0;
		switch ( array ) {
			case A::CAMERA: bytes = sizeof( pod::Camera::Viewports ); break;
			case A::TIME: bytes = sizeof( float ) * 4; break;
			case A::DRAW_COMMANDS: bytes = sizeof( pod::DrawCommand ) * elements; break;
			case A::INSTANCES: bytes = sizeof( pod::Instance ) * elements; break;
			case A::ADDRESSES: bytes = sizeof( pod::Instance::Addresses ) * elements; break;
			case A::LOD_METADATA: bytes = sizeof( pod::LODMetadata ) * elements; break;
			case A::JOINTS: case A::JOINTS_PREVIOUS: bytes = sizeof( pod::Matrix4f ) * elements; break;
			case A::OBJECTS: bytes = sizeof( pod::Instance::Object ) * elements; break;
			case A::MATERIALS: bytes = sizeof( pod::Material ) * elements; break;
			case A::TEXTURES: bytes = sizeof( pod::Texture ) * elements; break;
			case A::LIGHTS: bytes = sizeof( pod::Light ) * elements; break;
			default: break;
		}
		const bool uniform = array == A::CAMERA || array == A::TIME;
		if ( bytes == 0 ) {
			// the GI's and the path tracer's: nothing yet (a few zeros: a shader reads them as an empty grid), the light masks read back
			static const uint32_t nothing[32] = {};
			buffer.initialize( (const void*) nothing, sizeof( nothing ), array == A::GI_LIGHT_MASK ? ext::vulkan::enums::Buffer::STORAGE | ext::vulkan::enums::Buffer::TRANSFER_SRC : ext::vulkan::enums::Buffer::STORAGE );
			return;
		}
		buffer.initialize( (const void*) nullptr, bytes, uniform ? ext::vulkan::enums::Buffer::UNIFORM : ext::vulkan::enums::Buffer::STORAGE );
	}
}

uf::renderer::SceneId ext::vulkan::createScene() {
	std::lock_guard<std::mutex> lock( ::scenesMutex );
	uint32_t slot;
	if ( !::unused.empty() ) { slot = ::unused.back(); ::unused.pop_back(); }
	else { slot = (uint32_t) ::scenes.size(); ::scenes.emplace_back(); ::generations.emplace_back( 1 ); }
	const uf::renderer::SceneId id = ( ::generations[slot] << SLOT_BITS ) | slot;
	auto& scene = ::scenes[slot];
	scene = Scene{};
	for ( size_t i = 0; i < ARRAYS; ++i ) ::make( scene.arrays[i], (uf::renderer::SceneArray) i );
	scene.live = true;
	return id;
}
void ext::vulkan::destroyScene( uf::renderer::SceneId id ) {
	std::lock_guard<std::mutex> lock( ::scenesMutex );
	auto* scene = ::sceneOf( id );
	if ( !scene ) return;
	auto& r = ::retired.emplace_back();
	for ( size_t i = 0; i < ARRAYS; ++i ) r.arrays[i] = scene->arrays[i];
	*scene = Scene{};
	const uint32_t slot = id & SLOT_MASK;
	::generations[slot] = ( ::generations[slot] + 1 ) & ( ~0u >> SLOT_BITS ) ? ( ::generations[slot] + 1 ) & ( ~0u >> SLOT_BITS ) : 1;
	::unused.emplace_back( slot );
}
bool ext::vulkan::uploadArray( uf::renderer::SceneId id, uf::renderer::SceneArray array, const void* data, size_t bytes, const uf::stl::vector<uf::renderer::ByteRange>& changed ) {
	std::lock_guard<std::mutex> lock( ::scenesMutex );
	auto* scene = ::sceneOf( id );
	if ( !scene || (size_t) array >= ARRAYS ) return false;
	auto& buffer = scene->arrays[(size_t) array];
	scene->sent[(size_t) array] = bytes;
	// the lights' projections, as the views' (backend.h, clipped)
	static thread_local uf::stl::vector<uint8_t> converted;
	if ( array == uf::renderer::SceneArray::LIGHTS && data && bytes ) {
		converted.assign( (const uint8_t*) data, (const uint8_t*) data + bytes );
		auto* lights = (pod::Light*) converted.data();
		for ( size_t i = 0; i < bytes / sizeof( pod::Light ); ++i ) lights[i].projection = ext::vulkan::clipped( lights[i].projection );
		data = converted.data();
	}
	if ( array == uf::renderer::SceneArray::LIGHTS && ext::vulkan::settings::pipelines::rt ) {
		if ( scene->lights.size() != bytes || std::memcmp( scene->lights.data(), data, bytes ) != 0 ) {
			scene->lights.assign( (const uint8_t*) data, (const uint8_t*) data + bytes );
			++scene->versions[(size_t) array];
		}
	} else ++scene->versions[(size_t) array];
	if ( const int t = ::tracedOf( array ); t >= 0 ) {
		auto& kept = scene->traced[t];
		const bool whole = changed.empty() || kept.size() != bytes;
		kept.resize( bytes );
		if ( whole ) std::memcpy( kept.data(), data, bytes );
		else for ( auto& range : changed ) if ( range.offset < bytes ) std::memcpy( kept.data() + range.offset, (const uint8_t*) data + range.offset, std::min<size_t>( range.length, bytes - range.offset ) );
		++scene->tracedVersion;
	}
	if ( changed.empty() ) return buffer.update( data, bytes );
	static thread_local uf::stl::vector<std::pair<size_t, size_t>> ranges;
	ranges.clear();
	for ( auto& range : changed ) ranges.emplace_back( range.offset, range.length );
	return buffer.updateRanges( data, bytes, ranges );
}
void ext::vulkan::setImages( uf::renderer::SceneId id, const uf::stl::vector<uf::renderer::TextureId>& flat, const uf::stl::vector<uf::renderer::TextureId>& cubes, int32_t sky ) {
	std::lock_guard<std::mutex> lock( ::scenesMutex );
	auto* scene = ::sceneOf( id );
	if ( !scene ) return;
	scene->flat = flat;
	scene->cubes = cubes;
	scene->skyPlace = sky;
	// the shaders read as many as the table holds (engine.scenes.textures.max.2D): said once for each count past it
	static size_t told = 0;
	const size_t limit = uf::config["engine"]["scenes"]["textures"]["max"]["2D"].as<size_t>( 4096 );
	if ( flat.size() > limit && flat.size() != told ) {
		told = flat.size();
		UF_MSG_ERROR( "The scene has {} 2D images and the shaders read {} (engine.scenes.textures.max.2D): the {} that are past it draw as white. Raise it (`materials` of the console says which)", flat.size(), limit, flat.size() - limit );
	}
}
bool ext::vulkan::sceneImages( uf::renderer::SceneId id, uf::stl::vector<uf::renderer::TextureId>& flat, uf::stl::vector<uf::renderer::TextureId>& cubes, int32_t& sky ) {
	std::lock_guard<std::mutex> lock( ::scenesMutex );
	auto* scene = ::sceneOf( id );
	if ( !scene ) return false;
	flat = scene->flat; cubes = scene->cubes; sky = scene->skyPlace;
	return true;
}
// what a TLAS of the scene is made of, as last sent: false when nothing of it was sent since `version`
bool ext::vulkan::sceneTraced( uf::renderer::SceneId id, uint64_t& version, uf::stl::vector<pod::Instance>& instances, uf::stl::vector<pod::Matrix4f>& models, uf::stl::vector<int32_t>& notOpaque ) {
	std::lock_guard<std::mutex> lock( ::scenesMutex );
	auto* scene = ::sceneOf( id );
	if ( !scene || scene->tracedVersion == version ) return false;
	version = scene->tracedVersion;
	const auto& rows = scene->traced[0];
	instances.resize( rows.size() / sizeof( pod::Instance ) );
	if ( !instances.empty() ) std::memcpy( (void*) instances.data(), rows.data(), instances.size() * sizeof( pod::Instance ) );
	const auto* objects = (const pod::Instance::Object*) scene->traced[1].data();
	models.resize( scene->traced[1].size() / sizeof( pod::Instance::Object ) );
	for ( size_t i = 0; i < models.size(); ++i ) models[i] = objects[i].model;
	// a material a ray may pass through: masked, blended, or thin glass
	const auto* materials = (const pod::Material*) scene->traced[2].data();
	notOpaque.resize( scene->traced[2].size() / sizeof( pod::Material ) );
	for ( size_t i = 0; i < notOpaque.size(); ++i ) {
		const auto& material = materials[i];
		const auto mode = material.modeAlpha;
		const bool thinGlass = material.factorTransmission > 0.0f && mode == pod::Material::AlphaMode::OPAQUE && ( material.factorThickness > 0.0f || material.factorRoughness <= 0.15f );
		notOpaque[i] = mode == pod::Material::AlphaMode::MASK || mode == pod::Material::AlphaMode::BLEND || mode == pod::Material::AlphaMode::ADDITIVE || thinGlass ? 1 : 0;
	}
	return true;
}
bool ext::vulkan::downloadArray( uf::renderer::SceneId id, uf::renderer::SceneArray array, void* data, size_t bytes ) {
	ext::vulkan::Buffer* buffer = NULL;
	{
		std::lock_guard<std::mutex> lock( ::scenesMutex );
		auto* scene = ::sceneOf( id );
		if ( !scene || (size_t) array >= ARRAYS ) return false;
		buffer = &scene->arrays[(size_t) array];
	}
	return buffer->download( data, bytes ); // (it waits for the GPU: not under the lock)
}
size_t ext::vulkan::arrayBytes( uf::renderer::SceneId id, uf::renderer::SceneArray array ) {
	std::lock_guard<std::mutex> lock( ::scenesMutex );
	auto* scene = ::sceneOf( id );
	return scene && (size_t) array < ARRAYS ? scene->arrays[(size_t) array].allocationInfo.size : 0;
}
size_t ext::vulkan::arrayLimit() { return ext::vulkan::device.properties.limits.maxStorageBufferRange; }
// what an array was last sent: its bytes, and a version (see Scene::versions)
size_t ext::vulkan::arraySent( uf::renderer::SceneId id, uf::renderer::SceneArray array, uint64_t* version ) {
	std::lock_guard<std::mutex> lock( ::scenesMutex );
	auto* scene = ::sceneOf( id );
	if ( !scene || (size_t) array >= ARRAYS ) { if ( version ) *version = 0; return 0; }
	if ( version ) *version = scene->versions[(size_t) array];
	return scene->sent[(size_t) array];
}
bool ext::vulkan::sceneLive( uf::renderer::SceneId id ) {
	std::lock_guard<std::mutex> lock( ::scenesMutex );
	return ::sceneOf( id ) != NULL;
}
void ext::vulkan::setSceneNoise( uf::renderer::SceneId id, const ext::vulkan::Texture3D& noise ) {
	std::lock_guard<std::mutex> lock( ::scenesMutex );
	if ( auto* scene = ::sceneOf( id ) ) scene->noise.aliasTexture( noise );
}
void ext::vulkan::setSceneSettings( uf::renderer::SceneId id, const ext::vulkan::Buffer& settings ) {
	std::lock_guard<std::mutex> lock( ::scenesMutex );
	if ( auto* scene = ::sceneOf( id ) ) scene->settings.aliasBuffer( settings );
}
const ext::vulkan::Buffer& ext::vulkan::sceneSettings( uf::renderer::SceneId id ) {
	std::lock_guard<std::mutex> lock( ::scenesMutex );
	const auto* scene = ::sceneOf( id );
	return scene && scene->settings.buffer ? scene->settings : ext::vulkan::Buffer::empty;
}
ext::vulkan::Texture3D ext::vulkan::sceneNoise( uf::renderer::SceneId id ) {
	std::lock_guard<std::mutex> lock( ::scenesMutex );
	const auto* scene = ::sceneOf( id );
	return scene && scene->noise.image ? scene->noise : ext::vulkan::Texture3D::empty;
}
ext::vulkan::Buffer& ext::vulkan::sceneArray( uf::renderer::SceneId id, uf::renderer::SceneArray array ) {
	std::lock_guard<std::mutex> lock( ::scenesMutex );
	auto* scene = ::sceneOf( id );
	if ( !scene || (size_t) array >= ARRAYS ) return ::none;
	return scene->arrays[(size_t) array];
}
// the ones let go of a tick ago; at the end, every one
void ext::vulkan::tickScenes( bool all ) {
	std::lock_guard<std::mutex> lock( ::scenesMutex );
	for ( size_t i = 0; i < ::retired.size(); ) {
		auto& r = ::retired[i];
		if ( !all && r.ticks-- > 0 ) { ++i; continue; }
		for ( auto& buffer : r.arrays ) buffer.destroy( !all );
		r = ::retired.back(); ::retired.pop_back();
	}
	if ( !all ) return;
	for ( auto& scene : ::scenes ) if ( scene.live ) for ( auto& buffer : scene.arrays ) buffer.destroy( false );
	::scenes.clear(); ::scenes.resize( 1 ); ::unused.clear(); ::generations.assign( 1, 1 );
}
#endif
