#pragma once

// the PVR backend's own (.agents/PVR.md): what its files share, kept out of the public headers
#include <uf/ext/pvr/formats.h>
#include <uf/ext/pvr/stream.h>
#include <uf/ext/pvr/vram.h>
#include <uf/utils/renderer/backend.h>
#include <uf/utils/raster/raster.h>
#include <uf/utils/mesh/mesh.h>
#include <uf/utils/image/image.h>
#include <mutex>

namespace ext {
	namespace pvr {
		// what the engine holds an id of: a slot and its generation (one more each time what was there is let go), so an id of one let go is no other's
		template<typename T>
		struct Pool {
			static constexpr uint32_t SLOT_BITS = 20, SLOT_MASK = ( 1u << SLOT_BITS ) - 1;
			struct Slot { T value{}; uint32_t generation = 1; bool live = false; };
			uf::stl::vector<Slot> slots = uf::stl::vector<Slot>( 1 ); // [0]: none
			uf::stl::vector<uint32_t> unused;

			uint32_t add( const T& value ) {
				uint32_t slot;
				if ( !unused.empty() ) { slot = unused.back(); unused.pop_back(); }
				else { slot = (uint32_t) slots.size(); slots.emplace_back(); }
				slots[slot].value = value;
				slots[slot].live = true;
				return ( slots[slot].generation << SLOT_BITS ) | slot;
			}
			T* get( uint32_t id ) {
				const uint32_t slot = id & SLOT_MASK;
				if ( !slot || slot >= slots.size() ) return NULL;
				auto& s = slots[slot];
				return s.live && s.generation == ( id >> SLOT_BITS ) ? &s.value : NULL;
			}
			bool remove( uint32_t id ) {
				if ( !get( id ) ) return false;
				auto& s = slots[id & SLOT_MASK];
				s.value = T{};
				s.live = false;
				const uint32_t next = ( s.generation + 1 ) & ( ~0u >> SLOT_BITS );
				s.generation = next ? next : 1;
				unused.emplace_back( id & SLOT_MASK );
				return true;
			}
			template<typename F> void each( F&& f ) { for ( uint32_t i = 1; i < slots.size(); ++i ) if ( slots[i].live ) f( ( slots[i].generation << SLOT_BITS ) | i, slots[i].value ); }
			size_t size() const { size_t n = 0; for ( auto& s : slots ) n += s.live; return n; }
			void clear() { slots.clear(); slots.resize( 1 ); unused.clear(); }
		};

		struct Texture {
			uf::renderer::TextureDesc desc;
			TextureLayout layout;
			uint32_t memory = vram::NONE; // its place in video memory, NONE: nothing the PVR can draw
		};
		struct Scene {
			uf::stl::vector<uint8_t> arrays[(size_t) uf::renderer::SceneArray::COUNT]; // the ones the frame reads, as the engine gave them
			uf::stl::vector<uf::renderer::TextureId> flat, cubes; // its images (setImages): pod::Texture::index counts in flat
		};
		struct Mesh { const uf::Mesh* mesh = NULL; }; // the engine's, alive and as it was given until updateMesh or destroyMesh
		struct Drawable {
			uf::renderer::SceneId scene = 0;
			uf::renderer::MeshId mesh = 0;
			uf::renderer::DrawState state;
			bool visible = true;
		};
		struct View {
			uf::renderer::Camera camera;
			uf::renderer::ViewSettings settings;
			uf::renderer::SceneId scene = 0;
		};

		struct State {
			std::mutex mutex; // the engine's loaders make textures, meshes and arrays on their own threads
			Pool<Texture> textures;
			Pool<Scene> scenes;
			Pool<Mesh> meshes;
			Pool<Drawable> drawables;
			Pool<View> views;
			struct Retired { uint32_t memory = vram::NONE; uint8_t ticks = 2; }; // video memory a frame the PVR still draws may read
			uf::stl::vector<Retired> retired;
			Frame frame; // the last one sent
			uf::raster::Buffer<uint32_t> image; // what the reference drew of it (the PC's)
			struct { size_t headers = 0, vertices = 0, items = 0; } counts; // the last frame's
		};
		State& state();

		// resources.cpp
		uf::renderer::TextureId createTexture( const uf::Image&, const uf::renderer::TextureDesc& );
		void updateTexture( uf::renderer::TextureId, const uf::Image& );
		void destroyTexture( uf::renderer::TextureId );
		void releaseAll(); // every resource let go (destroy)
		void tickRetired( bool all );

		uf::renderer::ViewId createView( const uf::renderer::ViewDesc& );
		void destroyView( uf::renderer::ViewId );
		void setCamera( uf::renderer::ViewId, const uf::renderer::Camera& );
		void setSettings( uf::renderer::ViewId, const uf::renderer::ViewSettings& );
		void setScene( uf::renderer::ViewId, uf::renderer::SceneId );

		uf::renderer::SceneId createScene();
		void destroyScene( uf::renderer::SceneId );
		bool uploadArray( uf::renderer::SceneId, uf::renderer::SceneArray, const void* data, size_t bytes, const uf::stl::vector<uf::renderer::ByteRange>& changed );
		void setImages( uf::renderer::SceneId, const uf::stl::vector<uf::renderer::TextureId>& flat, const uf::stl::vector<uf::renderer::TextureId>& cubes, int32_t sky );

		uf::renderer::MeshId registerMesh( const uf::Mesh& );
		bool updateMesh( uf::renderer::MeshId, const uf::Mesh& );
		void destroyMesh( uf::renderer::MeshId );
		uf::renderer::DrawableId addDrawable( uf::renderer::SceneId, uf::renderer::MeshId, const uf::renderer::DrawState&, uf::stl::vector<pod::Primitive>* );
		void removeDrawable( uf::renderer::DrawableId );
		void setVisible( uf::renderer::DrawableId, bool );

		// frame.cpp: a view's frame of TA parameters (under the state's lock)
		void encode( State&, const View&, Frame& );
	}
}
