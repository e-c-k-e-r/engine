#pragma once

#include <uf/utils/image/atlas.h>
#include <uf/engine/object/object.h>
#include <uf/utils/math/transform.h>
#include <uf/utils/mesh/mesh.h>
#include <uf/utils/renderer/renderer.h>
#include <uf/utils/memory/unordered_map.h>
#include <uf/utils/memory/key_map.h>
#include <uf/utils/memory/queue.h>
#include <uf/engine/gi/brick.h>

#include <queue>
#include <memory>

#define UF_GRAPH_VARYING_MESH 1
#define UF_GRAPH_INDIRECT_DRAW 1

#include "pod.inl"
#include "mesh.inl"
#include "scene.inl"
#include "rig.inl"
#include "lightmap.inl"
#include "ambient.inl"


namespace pod {
	struct UF_API Graph {
		uf::stl::string name = "";
		uf::Serializer metadata;
		// What the code that runs every frame asks of `metadata` (a few string-keyed std::map lookups each: a lot more than the answer is worth on an SH4), kept until the metadata
		// is set again: whatever assigns or imports into `metadata` says so with uf::graph::metadataChanged() (the loaders do)
		uint32_t metadataRevision = 0;
		struct Flags {
			uint32_t revision = (uint32_t) -1;
			bool skinned = false;      // metadata["renderer"]["skinned"]
			bool drawArmature = false; // metadata["debug"]["draw"]["armature"]
			bool ragdolled = false;    // rigRagdoll has given the skin's joints bodies (not from the metadata: it is not recomputed with it)
		} flags;

		pod::Node root;
		uf::stl::vector<pod::Node> nodes; //

		// Render information
		uf::stl::vector<uf::stl::string> primitives; //
		uf::stl::vector<uf::stl::string> meshes; //

		uf::stl::vector<uf::stl::string> images; //
		uf::stl::vector<uf::stl::string> materials; //
		uf::stl::vector<uf::stl::string> textures; //
		uf::stl::vector<uf::stl::string> samplers; //

		// Lighting information
		uf::stl::unordered_map<uf::stl::string, pod::Light> lights;

		// Animations
		uf::stl::vector<uf::stl::string> skins;
		uf::stl::vector<uf::stl::string> animations;
		// Animation queue
		uf::stl::queue<uf::stl::string> sequence;
		// Animations that go on beside it, each its own and on the nodes of one skin: the creatures of a map each loop one, where the queue is one animation for the whole graph
		struct Player {
			uf::stl::string name;
			int32_t skin = -1; // (what has to make its joints again each time it moves)
			float speed = 1.0f;
			bool loop = true;
		};
		uf::stl::vector<Player> players;

		// Chains that are turned to a target and bones that spring, after the animation (see pod::Rig). It is made from the metadata, and runs when a graph is skinned
		pod::Rig rig;

		struct {
			struct {
				bool loop = true;
				float speed = 1;
				struct {
					float a = -std::numeric_limits<float>::max();
					float speed = 1 / 0.125f;
					uf::stl::unordered_map<int32_t, std::pair<pod::Transform<>, pod::Transform<>>> map;
				} override;

				uf::stl::string target = "";
			} animations;

			struct {
				bool enabled = false;

				float radius = 64.0f;
				float every = 4.0f;

				bool textures = true;
				bool animations = true;

				int32_t world = -1;
				int32_t player = -1;
				
				size_t hash = 0;
				float lastUpdate = 0;
			} stream;
		} settings;

		struct StreamRegistry {
			uf::stl::unordered_map<uf::stl::string, pod::AnimationStream> animations;
			uf::stl::unordered_map<uf::stl::string, pod::SkinStream> skins;
			uf::stl::unordered_map<uf::stl::string, pod::MeshStream> meshes;
			uf::stl::unordered_map<uf::stl::string, pod::ImageStream> images;
			uf::stl::unordered_map<uf::stl::string, pod::BvhStream> bvhs;

			uf::asset::Read::container_t queue;
		} streams;

		// Local storage, used for save/load
		struct Storage {
			enum StorageType : uint32_t {
				OBJECT,
				GRAPH,
				SCENE,
				GLOBAL,
			};

			uf::stl::KeyMap<uf::stl::vector<pod::Primitive>> primitives;
			uf::stl::KeyMap<uf::stl::vector<pod::Instance>> instances;
			uf::stl::KeyMap<uf::Mesh> meshes;

			uf::stl::KeyMap<pod::ImageTexture> images;
			uf::stl::KeyMap<pod::Material> materials;
			uf::stl::KeyMap<pod::Texture> textures;
			uf::stl::KeyMap<uf::renderer::Sampler> samplers;
			uf::stl::vector<pod::Light> lights;
			uf::stl::KeyMap<pod::Skin> skins;
			uf::stl::KeyMap<pod::Animation> animations;

			// maps without direct analogues
			uf::stl::KeyMap<pod::BVH> bvhs;
			uf::stl::KeyMap<uf::Atlas> atlases;
			uf::stl::KeyMap<pod::Instance::Object> objects;
			uf::stl::KeyMap<uf::stl::vector<pod::Matrix4f>> joints;
			uf::stl::KeyMap<uf::Entity*> entities;
			
			uf::stl::vector<uf::renderer::Texture2D> shadow2Ds;
			uf::stl::vector<uf::renderer::TextureCube> shadowCubes;
#if !UF_ENV_DREAMCAST
			// the static surfaces of the world as bricks of a signed distance (uf/engine/gi/brick.h): made as a graph is processed (`engine.scenes.gi.static`), and given to the shaders when it has changed (uf::gi::upload)
			std::shared_ptr<uf::gi::BrickGrid> giStatic; // (what is uploaded: the slices of giWorld merged)
			std::shared_ptr<uf::gi::StaticWorld> giWorld; // (the slices, by what streams together)
			bool giStaticDirty = false;
			// how many threads the passes that make the radiance of the grid take (the command buffers are recorded with them)
			struct GIPass { uint32_t surface = 0, bricks = 0; uint32_t lattice[4] = {}; } giPass;
			uint32_t giLightWords = 0; // how many words the masks of the lights of the grid have in `giLightMask` (0: none): see uf::gi::growLightMasks
#endif

			// the lights that make the lightmaps change (Source's styles, Dark's animated lights), and how bright they are
			pod::LightLayers lightLayers;

			// the ambient light about places, and the objects that are given the light of the place they are in as they move (by their key in `objects`)
			pod::AmbientProbes ambientProbes;
			uf::stl::unordered_set<uf::stl::string> ambientFollowers;

			// flattened variants
			uf::stl::vector<pod::Primitive> flattenedPrimitives;

			struct Buffer {
				uf::renderer::Buffer camera;
				uf::renderer::Buffer drawCommands;
				uf::renderer::Buffer instance;
				uf::renderer::Buffer addresses;
				uf::renderer::Buffer lodMetadata;
				uf::renderer::Buffer joint;
				uf::renderer::Buffer jointPrevious; // (the joints of the tick before: where a skinned model's vertices were, for the motion vectors)
				uf::renderer::Buffer object;
				uf::renderer::Buffer material;
				uf::renderer::Buffer texture;
				uf::renderer::Buffer light;
				uf::renderer::Buffer giPages; // (see uf::gi::upload)
				uf::renderer::Buffer giVoxels;
				uf::renderer::Buffer giRadiance; // (what the grid sends: a radiance for every voxel of a brick and the levels above it, half floats, written by the passes of the deferred render mode)
				uf::renderer::Buffer giLattice; // (the levels of it above the bricks)
				uf::renderer::Buffer giSurface; // (the voxels at the surface: the ones the radiance is made for)
				uf::renderer::Buffer giCascades; // (the radiance cascades: probes with a radiance for each of their directions, made every frame when `engine.scenes.gi.cascades` is set)
				uf::renderer::Buffer giDynDraws; // (what moves: the instances that are not of the static world, and how many triangles each has: what the pass that voxelizes them reads)
				uf::renderer::Buffer giDynamic; // (the voxels of what moves, in a volume about the eye: a key for the nearest triangle and the voxel's 3 words, 4 words a voxel, then which bricks have any. Made every frame)
				uf::renderer::Buffer giLightMask; // (which lights can be seen from each voxel of the static grid: see uf::gi::lightMasksOn)
				uf::renderer::Buffer giScreen; // (what the grid gives a pixel, for one in four: 16 bytes a sample, see giScreenPass; made as large as the frame is)
				uf::renderer::Buffer giDynRadiance; // (what they send: a radiance for each voxel and the levels above them, half floats)
				uf::renderer::Buffer ptFilter; // (the passes of the filter of that light, two of them in turn, 8 bytes a pixel each: see display/pt/filter.comp.slang)
				uf::renderer::Buffer ptAux; // (what the surface of each pixel takes of that light, and whether the pixel has any: 4 bytes a pixel)
				uf::renderer::Buffer ptTemporal; // (what the paths made for the pixels of this frame and the one before, 16 bytes each: the light, and where it is, so that the next frame knows what it can have of it)
				uf::renderer::Buffer ptEmitters; // (the draws that glow, for the paths that pick one of them to light a place by: 16 bytes each, a header first. See `ptEmitterSample`)
				uf::renderer::Buffer ptHistory; // (what the paths of a view that stands still have added up to, 16 bytes a pixel: see `rt.accumulate`; made as large as the frame is)

				uf::renderer::Texture2D depthPyramid;
			} buffers;

			// what graph::tick walks every frame: the slots of the entity and the object of every key, with the entity's transform found once (see uf::graph::tick( Storage& ))
			struct TickCache {
				struct Item {
					uf::Entity** entity = NULL; // (the slots in the maps, not the entities: a key that is given another entity is seen)
					pod::Instance::Object* object = NULL;
					uint32_t revision = (uint32_t) -1; // of the entity's set of components, when `transform` was looked up
					pod::Transform<>* transform = NULL;
					pod::Transform<> flat; // the flattened transform `object->model` was made from
					bool flatValid = false;
					bool prevStale = false; // the object moved last tick, so `previous` is not its model yet (it is, from the tick after)
					bool follows = false; // it is given the ambient light of the place it is in as it moves (`ambientFollowers`)
					pod::Vector3f ambientAt = {}; // where it was last given it
					bool ambientValid = false;
				};
				uf::stl::vector<Item> items;
				uint32_t entitiesRevision = (uint32_t) -1, objectsRevision = (uint32_t) -1;
				size_t keys = 0;
				// what the object buffer was last given by the tick, kept between ticks: an object that did not move is not touched, copied or compared again, and a frame in which none
				// did not upload the buffer (a staged upload is a transfer submit that is waited for). Whoever else writes that buffer (aggregate) says so with `uploadedValid = false`
				// and the tick starts from the objects in the storage again
				uf::stl::vector<pod::Instance::Object> objects;
				bool uploadedValid = false;
				// the same for the joints: what the last tick had, which the previous-joints buffer is given when these change (and these once they stop, `jointsSettled`)
				uf::stl::vector<pod::Matrix4f> joints;
				bool jointsSettled = false;
				// where what an object draws is, in the space of the object (x, y, z, and the radius of a sphere that has all of it: w < 0 when it is not known), by the object's place in the buffer; made with the instances
				// (see the tick), for where what moved was
				uf::stl::vector<pod::Vector4f> bounds;
				uf::stl::vector<uint8_t> skinned; // (it has joints: its bounds are those of the pose it was made in)
				TickCache() = default;
				TickCache( const TickCache& ) {} // (it points into the storage it was made for: a copy starts without)
				TickCache& operator=( const TickCache& ) { items.clear(); keys = 0; entitiesRevision = objectsRevision = (uint32_t) -1; objects.clear(); uploadedValid = false; joints.clear(); jointsSettled = false; bounds.clear(); skinned.clear(); return *this; }
			} tickCache;

			// What the last tick changed of what is drawn, for whatever keeps a picture of it (a shadow map holds what was in reach of its light: it is drawn again when something in reach changed, see ext::ExtSceneBehavior):
			// the spheres (world space, x y z and the radius) that every object that moved took before and after, and the ones of the skinned ones whose joints changed, and `all` when what changed has no place (the graph
			// was made again, an object has no bounds). Made by the tick, under `mutex`: see uf::graph::changedWithin
			struct Changed {
				uf::stl::vector<pod::Vector4f> spheres;
				bool all = false;
				uint64_t version = 0; // (how many ticks changed any)
			} changed;

			bool stale = false;
			bool shouldRebind = false; 

			// the key of the cube map in `images` that is the sky (a Source map's `skyname`, made by its importer): what the scene shows behind the world instead of its own, when there is one (under `mutex`: the graph that has it is processed on another thread)
			uf::stl::string sky;

			std::shared_ptr<std::mutex> mutex = std::make_shared<std::mutex>();
		}/* storage*/;

		pod::Graph::Storage* storage = NULL;
	};
}

namespace uf {
	namespace graph {
		extern UF_API size_t initialBufferElements;
		extern UF_API uint32_t storageMode;
		extern UF_API pod::Graph::Storage globalStorage;
	}
}

namespace uf {
	namespace graph {
		// Whether the last tick of the storage changed something that is drawn within `sphere` (x y z and the radius, in the world): what an object that moved, and what has joints that changed, took. True when what changed has no place
		bool UF_API changedWithin( pod::Graph::Storage& storage, const pod::Vector4f& sphere );
		pod::Node* UF_API find( pod::Graph& graph, int32_t index );
		pod::Node* UF_API find( pod::Graph& graph, const uf::stl::string& name );

		inline void metadataChanged( pod::Graph& graph ) { ++graph.metadataRevision; }
		const pod::Graph::Flags& UF_API flags( pod::Graph& );
		inline bool skinned( pod::Graph& graph ) { return flags( graph ).skinned; }

		pod::Matrix4f UF_API local( pod::Graph&, int32_t );
		pod::Matrix4f UF_API matrix( pod::Graph&, int32_t );

		pod::Graph::Storage& UF_API getStorage( pod::Graph& );
		pod::Graph::Storage& UF_API getStorage( uf::Object& );
		
		const pod::Graph::Storage& UF_API getStorage( const pod::Graph& );
		const pod::Graph::Storage& UF_API getStorage( const uf::Object& );

	//	void UF_API process( uf::Object& entity );
		void UF_API initializeGraphics( pod::Graph& graph, uf::Object& entity, uf::Mesh& mesh, uf::stl::vector<pod::Primitive>& );
		void UF_API process( pod::Graph& graph );
		void UF_API process( pod::Graph& graph, int32_t, uf::Object& parent );
		void UF_API reload( pod::Graph& );
		void UF_API initialize( pod::Graph& graph );

		void UF_API update( pod::Graph& );
		void UF_API update( pod::Graph&, float );

		void UF_API updateAnimation( pod::Graph&, float );
		// what runs after the animation has put the nodes where it has them: the chains that have a target are solved for it and the spring bones go on (the graph's `ik` and `springs` metadata)
		void UF_API solveRig( pod::Graph&, float delta );
		// Asks a chain to put its end at a place in the world (by `weight`, 0 to 1: how much of the way from the animation's pose), turned to a rotation if one is given, until it is released. False if the graph has no chain of the name
		bool UF_API ikTarget( pod::Graph&, const uf::stl::string& chain, const pod::Vector3f& world, float weight = 1.0f );
		bool UF_API ikRotation( pod::Graph&, const uf::stl::string& chain, const pod::Quaternion<>& world, float weight = 1.0f );
		bool UF_API ikRelease( pod::Graph&, const uf::stl::string& chain = "" ); // (no name: all of them)
		// The same for a ragdoll: the end of the chain (a hand) is pulled to a place in the world by the physics, softly (`frequency` a second, `damping` 1 for none overshoot, at most `maxForce`), and what the rest of the
		// ragdoll weighs is what it is made to pull, so it drags the ragdoll by it. False if the graph has no such chain, or its joints have no body
		bool UF_API ragdollPin( pod::Graph&, const uf::stl::string& chain, const pod::Vector3f& world, float frequency = 6.0f, float damping = 1.0f, float maxForce = std::numeric_limits<float>::max() );
		bool UF_API ragdollRelease( pod::Graph&, const uf::stl::string& chain = "" );
		void UF_API updateAnimation( pod::Graph&, pod::Node& );
		// How bright a light that makes lightmaps change is (Source's light style, Dark's animated light by its object's number): 1 is as it was baked, 0 is off. The atlases are made again, for the faces that have the light, on
		// the next tick (`updateLightmaps`, which does it and sends what changed to the GPU; the number of tiles it made is returned, `upload` false for a test with no renderer)
		void UF_API setLightLevel( pod::Graph::Storage&, int32_t id, float level );
		void UF_API setLightLevel( int32_t id, float level ); // (the current scene's)
		float UF_API lightLevel( int32_t id );
		// The ambient light of the place an object stands in, from its node's metadata (`ambient`, or `valve.ambient`): six colours, [r, g, b] each, for +x -x +y -y +z -z in world axes. False when it has none. The shaders use it for the
		// surfaces of the object that are not lightmapped (see common/ambient.slangh): whatever knows what light is about a place, an importer or a script, can give it
		bool UF_API ambientFromMetadata( ext::json::Value& metadata, pod::Instance::Object& object );
		// Gives an object that moves the ambient light of the place it has moved to: the probes' light there, when it is `step` metres or more from where it was last given it (`at`, which is where it was then; a
		// first time, `valid` false, is always). True when it was given. An object with no probes about it is left as it was
		// What a graph keeps of its probes when it is saved (the probes as they are, one after the other), and the other way
		bool UF_API packAmbientProbes( const pod::AmbientProbes& probes, uf::stl::vector<uint8_t>& blob );
		bool UF_API unpackAmbientProbes( const uf::stl::vector<uint8_t>& blob, pod::AmbientProbes& probes );
		// The materials of a graph's cache: `count` of them in `bytes`. The size of one in the file is the one it was written with, so a cache from before the materials had a transmission (80 bytes) is read as far as it goes and the rest
		// of each are the defaults; empty when a material would be smaller than that (it is not a cache of materials)
		uf::stl::vector<pod::Material> UF_API unpackMaterials( const uint8_t* data, size_t bytes, size_t count );
		bool UF_API followAmbient( const pod::AmbientProbes& probes, const pod::Vector3f& position, pod::Vector3f& at, bool& valid, pod::Instance::Object& object, float step = 0.5f );
		size_t UF_API updateLightmaps( pod::Graph::Storage&, bool upload = true );
		void UF_API override( pod::Graph& );
		void UF_API animate( pod::Graph&, const uf::stl::string&, float = 1, bool = true );

		uf::stl::vector<pod::Bone> collectBones( const pod::Graph& graph, const pod::Node& node );
		uf::stl::vector<pod::OBB> obbFromSkin( const pod::Graph& graph, const pod::Node& node );
		void rigRagdoll( pod::Graph& graph, pod::Node& node );
		
		void UF_API destroy( pod::Graph& );
		
		void UF_API initialize();
		void UF_API tick();
		void UF_API render();
		void UF_API destroy( bool soft = false );

		void UF_API initialize( uf::Object&, size_t = uf::graph::initialBufferElements );
		void UF_API initialize( pod::Graph::Storage&, size_t = uf::graph::initialBufferElements );
		void UF_API tick( uf::Object& );
		bool UF_API tick( pod::Graph::Storage& );
		void UF_API render( uf::Object& );
		void UF_API render( pod::Graph::Storage& );
		void UF_API destroy( uf::Object&, bool soft = false );
		void UF_API destroy( pod::Graph::Storage&, bool soft = false );

		void UF_API aggregate();
		void UF_API aggregate( uf::Object&, pod::Graph::Storage& );

		void UF_API load( pod::Graph&, const uf::stl::string&, const uf::Serializer& = ext::json::null() );
		inline pod::Graph load( const uf::stl::string& filename, const uf::Serializer& metadata = ext::json::null() ) {
			// do some deprecation warning or something because this actually is bad for doing a copy + dealloc
			pod::Graph graph;
			load( graph, filename, metadata );
			return graph;
		}

		pod::Graph& UF_API convert( uf::Object&, bool = false ); // converts an object into a graph
		void UF_API preprocess( pod::Graph&, const uf::Serializer& = ext::json::null(), const uf::stl::string& = "" ); // applies pre-processing for format importing
		void UF_API postprocess( pod::Graph& ); // applies post-processing for format importing
		void UF_API import( pod::Graph::Storage& to, pod::Graph::Storage& from, bool move = true  ); // moves storage from one to the other
		size_t UF_API releaseReplacedImages( pod::Graph::Storage& to, pod::Graph::Storage& from, size_t* shared = NULL ); // frees the images `to` has that `from` has another of the same name for (what import replaces): how many. When the one that comes in has the very pixels of the one that is there (a model that is in a scene twice), it is the one that is there that is kept, for both (`shared` of them)
		uf::stl::string UF_API save( const pod::Graph&, const uf::stl::string& ); // saves a graph to disk

		uf::stl::string UF_API print( const pod::Graph& graph );
		uf::Serializer UF_API stats( const pod::Graph& graph );
		void UF_API reload( pod::Graph& graph );
		void UF_API reload( pod::Graph& graph, pod::Node& node );
		void UF_API reload();

		// access helpers
		// to-do: the other storage values (although I don't foresee ever needing more)
		uf::stl::string UF_API getMaterialName( pod::Graph& graph, size_t id );
		pod::Material UF_API getMaterial( pod::Graph& graph, size_t id );
		pod::Primitive UF_API getPrimitive( pod::Graph& graph, size_t id );
		pod::Instance UF_API getInstance( pod::Graph& graph, size_t id );
	}
}

namespace uf {
	namespace lightmap {
		// RGBE as the atlases have it: a byte for each of r, g, b (a mantissa, over 255) and the exponent plus 128: the light is (byte / 255) * 2^(exponent byte - 128)
		pod::Vector3f UF_API decode( const uint8_t* rgbe );
		void UF_API encode( const pod::Vector3f& color, uint8_t* rgbe );
		float UF_API level( const pod::LightLayers&, int32_t id );
		// Source's own light styles 1 to 12 (0 is steady): how bright one is at a time, a tenth of a second to a letter of its pattern
		float UF_API preset( int32_t style, double seconds );
		// a tile as it is with the lights at their levels: what is always on and the layers of the lights that are on, each as bright as its light, written to `out` (4 bytes a texel, the size of the tile)
		void UF_API composite( const pod::LightmapTile&, const pod::LightLayers&, uint8_t* out );
		// What a graph keeps of its layers when it is saved, for the atlases in `imageKeys` (the graph's own images): the structure in `json` and the pixels in `blob`. False when there is nothing to keep.
		// `unpack` reads them back (the atlas keys with `keyPrefix` in front, as the graph's other names are), and leaves `lights` as it was if what it is given is not whole
		bool UF_API pack( const pod::LightLayers& lights, const uf::stl::vector<uf::stl::string>& imageKeys, ext::json::Value& json, uf::stl::vector<uint8_t>& blob );
		bool UF_API unpack( ext::json::Value& json, const uf::stl::vector<uint8_t>& blob, const uf::stl::string& keyPrefix, pod::LightLayers& lights );
	}
}

namespace pod {
	namespace payloads {
		struct QueueAnimationPayload {
			bool loop = true;
			float speed = 1.0f;
			uf::stl::string name = "";
		};
	}
}