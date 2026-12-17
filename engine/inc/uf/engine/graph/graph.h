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
#include "rig.inl"
#include "lightmap.inl"
#include "ambient.inl"

namespace graphdetail { struct Layout; }

namespace pod {
	struct Graph;
	struct World;
	// what a node entity of a graph is drawn as: the renderer's (its graphic, pipelines and sets are the backend's), made by the graph and let go with it
	struct UF_API Drawable {
		uf::renderer::DrawableId id = 0;
		uf::renderer::MeshId mesh = 0;
		// what it was made from (uf::graph::initializeGraphics), to be made again after a restart; lost: it had an id when the renderer went
		pod::Graph* graph = NULL;
		uf::Mesh* source = NULL;
		uf::stl::vector<pod::Primitive>* draws = NULL;
		uf::stl::string key;
		bool lost = false;
	};

	struct UF_API Graph {
		uf::stl::string name = "";
		uf::Serializer metadata;
		uint32_t metadataRevision = 0;
		struct Flags {
			uint32_t revision = (uint32_t) -1;
			bool skinned = false; // metadata["renderer"]["skinned"]
			bool drawArmature = false; // metadata["debug"]["draw"]["armature"]
			bool ragdolled = false;
		} flags;

		pod::Node root;
		uf::stl::vector<pod::Node> nodes; //

		// Render information
		uf::stl::vector<uf::stl::string> primitives; //
		uf::stl::vector<uf::stl::string> meshes; //
		// what bodies are made of instead of what is drawn (a model's collision model): meshes of the storage that are not drawn, each a drawn mesh's
		// (uf::graph::colliderOf)
		uf::stl::vector<uf::stl::string> colliders;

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
		// animations beside the queue, each its own on the nodes of one skin
		struct Player {
			uf::stl::string name;
			int32_t skin = -1;
			float speed = 1.0f;
			bool loop = true;
		};
		uf::stl::vector<Player> players;

		// ik chains and spring bones after the animation, made from the metadata
		pod::Rig rig;

		struct {
			struct {
				bool loop = true;
				float speed = 1;
				float time = 0;
				uf::stl::string timed;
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
				// max textures a reload starts reading, the rest next time (0: no limit)
				int32_t texturesPerReload = 0;
				// `detail`: images that only draw at a coarser lod get a halved texture, remade when they come nearer
				bool detail = false;
				int32_t detailPerReload = 16;
				bool animations = true;

				int32_t world = -1;
				int32_t player = -1;
				// level each draw of the world mesh is at in memory (uf::graph::setWorldDraws), empty until set
				uf::stl::vector<int8_t> draws;
				
				size_t hash = 0;
				float lastUpdate = 0;
			} stream;
			bool minified = false; // a saved graph's meshes read minified (the renderer's caps().minified when it was read)
		} settings;

		struct StreamRegistry {
			uf::stl::unordered_map<uf::stl::string, pod::AnimationStream> animations;
			uf::stl::unordered_map<uf::stl::string, pod::SkinStream> skins;
			uf::stl::unordered_map<uf::stl::string, pod::MeshStream> meshes;
			uf::stl::unordered_map<uf::stl::string, pod::ImageStream> images;
			uf::stl::unordered_map<uf::stl::string, pod::BvhStream> bvhs;

			uf::asset::Read::container_t queue;
			// what its reloads asked to be read and has not arrived: none is asked again meanwhile (another graph's do not hold its back)
			size_t outstanding = 0;
			double outstandingSince = 0;
		} streams;

		// Local storage, used for save/load
		struct Storage {
			enum StorageType : uint32_t {
				OBJECT,
				GRAPH,
				SCENE,
				GLOBAL,
			};

			uf::renderer::SceneId scene = 0; // what it is on the GPU: the renderer's (uf::graph::initialize makes it, destroy lets it go)

			uf::stl::KeyMap<uf::stl::vector<pod::Primitive>> primitives;
			uf::stl::KeyMap<uf::stl::vector<pod::Instance>> instances;
			uf::stl::KeyMap<uf::Mesh> meshes;

			uf::stl::KeyMap<pod::ImageTexture> images{ false };
			uf::stl::KeyMap<pod::Material> materials;
			uf::stl::KeyMap<pod::Texture> textures;
			uf::stl::KeyMap<pod::TextureSampler> samplers;
			uf::stl::vector<pod::Light> lights;
			uf::stl::KeyMap<pod::Skin> skins;
			uf::stl::KeyMap<pod::Animation> animations;

			// maps without direct analogues
			uf::stl::KeyMap<pod::BVH> bvhs;
			uf::stl::KeyMap<uf::Atlas> atlases;
			uf::stl::KeyMap<pod::Instance::Object> objects{ false };
			uf::stl::KeyMap<uf::stl::vector<pod::Matrix4f>> joints{ false };
			uf::stl::KeyMap<uf::Entity*> entities{ false };
			
#if !UF_ENV_DREAMCAST
			// static surfaces as signed distance bricks (uf/engine/gi/brick.h), uploaded to the shaders when changed
			std::shared_ptr<uf::gi::BrickGrid> giStatic;
			std::shared_ptr<uf::gi::StaticWorld> giWorld; // the slices, by what streams together
			bool giStaticDirty = false;
			// threads the radiance passes take
			struct GIPass { uint32_t surface = 0, bricks = 0; uint32_t lattice[4] = {}; } giPass;
			uint32_t giLightWords = 0;
			// mask file state: grid key, whether still to save or read, ticks since
			uint64_t giMaskKey = 0; uint8_t giMaskState = 0; uint8_t giMaskTries = 0; uint32_t giMaskTicks = 0;
			uf::stl::vector<uint64_t> giBrickKeys;
#endif

			// lights that change lightmaps (Source styles, Dark animated lights) and their brightness
			pod::LightLayers lightLayers;

			// ambient light about places, and objects given the light of their place as they move
			pod::AmbientProbes ambientProbes;

			// what each material is to walk on and hit (its surface: by its key here), and each surface's sounds by event, as the graphs in it say them
			// (their importers': graph.metadata.surfaces and .sounds), put here as each is processed: what uf::graph::soundOf plays
			uf::stl::unordered_map<uf::stl::string, uf::stl::string> surfaces;
			ext::json::Value sounds;
			uf::stl::unordered_set<uf::stl::string> ambientFollowers;

			// flattened variants
			uf::stl::vector<pod::Primitive> flattenedPrimitives;

			struct TickCache {
				struct Item {
					uf::Entity** entity = NULL;
					pod::Instance::Object* object = NULL;
					uint32_t revision = (uint32_t) -1;
					pod::Transform<>* transform = NULL;
					pod::Transform<> flat;
					bool flatValid = false;
					bool prevStale = false;
					bool follows = false;
					pod::Vector3f ambientAt = {}; // where it was last given it
					bool ambientValid = false;
				};
				uf::stl::vector<Item> items;
				uint32_t entitiesRevision = (uint32_t) -1, objectsRevision = (uint32_t) -1;
				size_t keys = 0;
				// last uploaded objects so unmoved ones are not touched; set uploadedValid = false after writing the buffer elsewhere
				uf::stl::vector<pod::Instance::Object> objects;
				bool uploadedValid = false;
				// same for the joints, given to the previous-joints buffer when these change
				uf::stl::vector<pod::Matrix4f> joints;
				bool jointsSettled = false;
				// where an object's draws are in its own space (xyz and sphere radius, w < 0 unknown)
				uf::stl::vector<pod::Vector4f> bounds;
				uf::stl::vector<uint8_t> skinned;
				TickCache() = default;
				TickCache( const TickCache& ) {}
				TickCache& operator=( const TickCache& ) { items.clear(); keys = 0; entitiesRevision = objectsRevision = (uint32_t) -1; objects.clear(); uploadedValid = false; joints.clear(); jointsSettled = false; bounds.clear(); skinned.clear(); return *this; }
			} tickCache;

			// how draws are laid out in the flat arrays, kept between ticks so only changes are sent
			struct DrawLayout {
				std::shared_ptr<graphdetail::Layout> layout;
				DrawLayout() = default;
				DrawLayout( const DrawLayout& ) {}
				DrawLayout& operator=( const DrawLayout& ) { layout.reset(); return *this; }
			} drawLayout;

			// what the last tick changed for things that cache a picture: bounding spheres before and after,
			// `all` when unknown. Made by the tick under `mutex`
			struct Changed {
				uf::stl::vector<pod::Vector4f> spheres;
				bool all = false;
				uint64_t version = 0; // how many ticks changed any
			} changed;

			bool stale = false;
			bool shouldRebind = false; 

			// key of the sky cube map in `images`, under `mutex` as its graph is processed on another thread
			uf::stl::string sky;
			// its fog by distance (graph metadata `fog`: from, to, most, color), what a scene with none of its own is fogged by, under `mutex`
			struct { pod::Vector3f distance = {}, color = {}; } fog;

			std::shared_ptr<std::mutex> mutex = std::make_shared<std::mutex>();
		}/* storage*/;

		pod::Graph::Storage* storage = NULL;

		// storage the graph was put in, a graph is given back to it (a reloaded scene has its own)
		pod::Graph::Storage* home = NULL;
		std::weak_ptr<std::mutex> homeAlive;
		bool released = false;
		// what its importer keeps to read its parts again (a Source map's pakfile mount): let go with it (released or destroyed)
		std::shared_ptr<void> source;
		// what the graph is called by in storage with no name for it, 0 until asked
		uint32_t token = 0;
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
		// whether the last tick changed something drawn within `sphere` (world xyz + radius)
		bool UF_API changedWithin( pod::Graph::Storage& storage, const pod::Vector4f& sphere );
		pod::Node* UF_API find( pod::Graph& graph, int32_t index );
		pod::Node* UF_API find( pod::Graph& graph, const uf::stl::string& name );
		// the node an entity is of (in the graph of the nearest of its parents that has one), and that graph
		pod::Node* UF_API nodeOf( uf::Object& entity, pod::Graph** graph = NULL );
		// a joint held where its entity was put goes back to the animation
		bool UF_API letGo( uf::Object& entity );

		inline void metadataChanged( pod::Graph& graph ) { ++graph.metadataRevision; }
		const pod::Graph::Flags& UF_API flags( pod::Graph& );
		inline bool skinned( pod::Graph& graph ) { return flags( graph ).skinned; }

		pod::Matrix4f UF_API local( pod::Graph&, int32_t );
		pod::Matrix4f UF_API matrix( pod::Graph&, int32_t );

		pod::Graph::Storage& UF_API getStorage( pod::Graph& );
		pod::Graph::Storage& UF_API getStorage( uf::Object& );
		
		const pod::Graph::Storage& UF_API getStorage( const pod::Graph& );
		const pod::Graph::Storage& UF_API getStorage( const uf::Object& );
		pod::AABB UF_API bounds( pod::Graph& graph, const pod::Matrix4f& into = uf::matrix::identity() ); // its meshes': every mesh node's through the node's place, then `into` (none: the world's); min over max when it has none

	//	void UF_API process( uf::Object& entity );
		// a node's drawable (pod::Drawable): the renderer's, made of its mesh (registered once per key) and its draws (their device addresses are written into them)
		void UF_API initializeGraphics( pod::Graph& graph, uf::Object& entity, uf::Mesh& mesh, uf::stl::vector<pod::Primitive>&, const uf::stl::string& key );
		// what draws a graph made again, its states read from its metadata again (`renderer`, `shaders`, `baking`): each of the scene's drawables of it; how many
		size_t UF_API redraw( pod::Graph& graph );
		void UF_API process( pod::Graph& graph );
		void UF_API process( pod::Graph& graph, int32_t, uf::Object& parent );
		void UF_API reload( pod::Graph& );
		void UF_API initialize( pod::Graph& graph );
		// token a graph is called by in a storage for what has no name, made on first ask, never 0
		uint32_t UF_API tokenOf( pod::Graph& );
		// What the object of a node is once it was given back
		constexpr int32_t OBJECT_GIVEN_BACK = std::numeric_limits<int32_t>::min();
		// gives back what the graph put in its storage, leaving holes so the rest does not move
		bool UF_API release( pod::Graph& );
		// only what one node put in storage: object, joints, instances and static grid slices
		bool UF_API release( pod::Graph&, pod::Node& );
		bool UF_API release( uf::Object& );

		// what the draws of a key are made from changed, lay them out and send again next tick; all keys or those a graph named
		void UF_API touch( pod::Graph::Storage&, const uf::stl::string& key );
		void UF_API touch( pod::Graph::Storage& );
		void UF_API touch( pod::Graph& );

		void UF_API update( pod::Graph& );
		void UF_API update( pod::Graph&, float );

		void UF_API updateAnimation( pod::Graph&, float );
		// solve ik chains and spring bones after the animation
		void UF_API solveRig( pod::Graph&, float delta );
		// asks a chain to put its end at a place in the world until released, `weight` 0-1 from the animation's pose
		// false if the graph has no chain of that name
		bool UF_API ikTarget( pod::Graph&, const uf::stl::string& chain, const pod::Vector3f& world, float weight = 1.0f );
		bool UF_API ikRotation( pod::Graph&, const uf::stl::string& chain, const pod::Quaternion<>& world, float weight = 1.0f );
		bool UF_API ikRelease( pod::Graph&, const uf::stl::string& chain = "" ); // no name: all of them
		// same for a ragdoll: the end of the chain is pulled to a world place softly
		bool UF_API ragdollPin( pod::Graph&, const uf::stl::string& chain, const pod::Vector3f& world, float frequency = 6.0f, float damping = 1.0f, float maxForce = std::numeric_limits<float>::max() );
		bool UF_API ragdollRelease( pod::Graph&, const uf::stl::string& chain = "" );
		void UF_API updateAnimation( pod::Graph&, pod::Node& );
		// light style level: 1 as baked, 0 off, atlases remade next tick
		void UF_API setLightLevel( pod::Graph::Storage&, int32_t id, float level );
		void UF_API setLightLevel( int32_t id, float level ); // the current scene's
		float UF_API lightLevel( int32_t id );
		// ambient of an object's place from node metadata, six colours (+x -x +y -y +z -z), false when none
		bool UF_API ambientFromMetadata( ext::json::Value& metadata, pod::Instance::Object& object );
		// an object's ambient cube (world axes) as the platform keeps it (floats for a shader, RGBE on the Dreamcast): set, and read back (false: none)
		void UF_API setAmbient( pod::Instance::Object& object, const pod::Vector3f cube[6] );
		bool UF_API ambientOf( const pod::Instance::Object& object, pod::Vector3f cube[6] );
		// gives a mover the ambient light of its place once it is `step` metres from where it last got it
		bool UF_API packAmbientProbes( const pod::AmbientProbes& probes, uf::stl::vector<uint8_t>& blob, uint32_t owner = 0 );
		bool UF_API unpackAmbientProbes( const uf::stl::vector<uint8_t>& blob, pod::AmbientProbes& probes, uint32_t owner = 0 );
		// materials of a graph's cache, `count` of them in `bytes`; older caches (80 bytes) read as far as they go, rest default
		uf::stl::vector<pod::Material> UF_API unpackMaterials( const uint8_t* data, size_t bytes, size_t count );

		// a material that is an asset of its own: a pack (or a folder) laid out as one, or a bare image
		// material.bin is the pod::Material as it is in memory (its texture indices say only which slots have an image), each slot an image beside it
		// (albedo.png, normal.png, ...), its Dreamcast variant as `<slot>.dtex.png`, and pack.json says each one's dtex format; a bare image is a
		// material with it as its albedo
		struct UF_API MaterialSlot {
			uf::stl::string slot, filename, dtex, dtexFormat;
			int32_t pod::Material::* index = NULL; // the material's field that is this slot's texture
		};
		bool UF_API readMaterial( const uf::stl::string& path, pod::Material& material, uf::stl::vector<MaterialSlot>& slots );
		// written as one (`path` a .pack), its images by slot (albedo, normal, emissive, occlusion, metallicRoughness, transmission)
		bool UF_API writeMaterial( const uf::stl::string& path, const pod::Material& material, const uf::stl::vector<std::pair<uf::stl::string, const uf::Image*>>& images );
		// an image as the Dreamcast reads it (64 px ARGB4444; a lightmap's 128 px RGB565, RGBE tone-mapped); false: no converter in this build
		bool UF_API dtexOf( const uf::Image& image, const uf::stl::string& name, uf::stl::vector<uint8_t>& out, uf::stl::string& format );
		uf::stl::string UF_API dtexFormatOf( const uf::Image& image, const uf::stl::string& name ); // (which of those it is)
		// a material pack's material.bin written again (its images kept): what the material is now, its texture indices only saying which slots it has
		bool UF_API rewriteMaterial( const uf::stl::string& path, const pod::Material& material );

		// what an entity's graphs are read from: its assets that are graphs (from its file's folder), not a pack or a graph's cache
		uf::stl::vector<uf::stl::string> UF_API sourcesOf( uf::Object& entity );
		// a graph read again from its source into one of its own (nothing of the scene's touched) and exported, with `exporter` over its metadata's;
		// one from a game's archives is written under `archives` (they are not written to); what was written, "" when nothing was
		uf::stl::string UF_API exportFrom( const uf::stl::string& source, const ext::json::Value& metadata, const ext::json::Value& exporter, const uf::stl::string& archives );
		bool UF_API followAmbient( const pod::AmbientProbes& probes, const pod::Vector3f& position, pod::Vector3f& at, bool& valid, pod::Instance::Object& object, float step = 0.5f );
		// probes from what baked lightmaps say of the surfaces (Dark's way, by cell and by side): a surface's light half a metre off it, in the cell of the
		// probe grid that is in, on the sides of the cube that face it; a side nothing faced has the cell's mean
		struct UF_API AmbientBake {
			struct Cell { pod::Vector3f at = {}; float weight = 0.0f; pod::Vector3f side[6] = {}; float sides[6] = {}; };
			float cell = 4.0f; // (the probes' grid's)
			uf::stl::unordered_map<uint64_t, Cell> cells;
			void add( const pod::Vector3f& middle, const pod::Vector3f& normal, float area, const pod::Vector3f& light );
			size_t into( pod::AmbientProbes& probes, uint32_t owner = 0 ) const; // how many
		};
		// a graph's lightmapped surfaces (each draw's st into its layer, `auxID`), where they are now; how many probes
		size_t UF_API ambientFromLightmaps( pod::Graph&, const uf::stl::vector<uf::Image>& layers, pod::AmbientProbes&, uint32_t owner = 0 );
		uf::stl::string UF_API probesOf( const pod::Graph& ); // where its bake left its probes: `<model>.probes` beside it
		size_t UF_API bakeAmbient( pod::Graph&, const uf::stl::vector<uf::Image>& layers ); // its probes from its lightmaps (RGBE, as baked), written there and used; how many
		size_t UF_API bakeAmbient( pod::Graph& ); // (from its lightmaps as they are written beside it)
		size_t UF_API readAmbient( pod::Graph& ); // those its bake left beside it, when it has none (read with it: an export holds them); how many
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
		// every image that has its pixels, uploaded again as it was described (`desc`): after a restart, when the renderer's textures are gone with it (one still held is not given back); how many
		size_t UF_API reupload( pod::Graph::Storage& );
		// a restart: what the storages and the drawables of every scene hold of the renderer is forgotten (lost, before it goes), then made again with the next (gained)
		size_t UF_API reading(); // what reloads asked to be read and has not arrived yet (a restart lets it arrive first)
		void UF_API lost();
		void UF_API gained();
		size_t UF_API readMeshesAgain( pod::Graph& ); // a saved graph's meshes read minified, read whole again for a renderer that does not draw them so (a swap); how many
		size_t UF_API readImagesAgain( pod::Graph& ); // its images read as the Dreamcast's layouts, read as themselves for a renderer that does not draw those (a swap); how many
		bool UF_API readFull( const pod::ImageTexture&, uf::Image& ); // the image itself of one held as the Dreamcast's layout of it (`full`), else false

		void UF_API aggregate();
		void UF_API aggregate( uf::Object&, pod::Graph::Storage& );

		void UF_API load( pod::Graph&, const uf::stl::string&, const uf::Serializer& = ext::json::null() );
		// what reads a kind of graph file, by its name ("graph.json") or its extension ("bsp"): each importer its own, registered at static initialization; also the asset loader of those files (read, then processed)
		typedef std::function<void( pod::Graph&, const uf::stl::string& filename, const uf::Serializer& metadata )> reader_t;
		bool UF_API registerReader( const uf::stl::vector<uf::stl::string>& keys, const reader_t& read );
		inline pod::Graph load( const uf::stl::string& filename, const uf::Serializer& metadata = ext::json::null() ) {
			// do some deprecation warning or something because this actually is bad for doing a copy + dealloc
			pod::Graph graph;
			load( graph, filename, metadata );
			return graph;
		}

		pod::Graph& UF_API convert( uf::Object&, bool = false );
		// puts what an entity draws in the storage, given back with the entity
		bool UF_API attach( uf::Object&, const uf::Serializer& options = ext::json::null() );
		void UF_API preprocess( pod::Graph&, const uf::Serializer& = ext::json::null(), const uf::stl::string& = "" ); // applies pre-processing for format importing
		void UF_API postprocess( pod::Graph& ); // applies post-processing for format importing
		// the lightmap STs of its meshes that ask for them (`exporter.unwrap`, or a tag's `unwrap mesh`): each lightmap page's (its draws' auxID) triangles, where
		// they are in the world, laid out by uf::mesh::unwrap (graph.metadata.baking: `resolution`, `unwrap` `padding`, `texelsPerUnit`, `angle`; a tag's `lightmap scale` its mesh's texels a unit to the rest's); how many pages
		size_t UF_API unwrap( pod::Graph& );
		void UF_API import( pod::Graph::Storage& to, pod::Graph::Storage& from, bool move = true  ); // moves storage from one to the other
		size_t UF_API releaseReplacedImages( pod::Graph::Storage& to, pod::Graph::Storage& from, size_t* shared = NULL );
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
		// what a material is to walk on and hit ("default" when its graph does not say), and a sound of that surface for an event (stepleft, stepright, impactsoft,
		// impacthard, scrapesmooth, scraperough, bulletimpact, rolling, break, strain): one of its waves, not the one it gave last, with a volume and a pitch
		// in the ranges it says; the surface's, else the default's, else what sounds/surfaces.json says of either; a filename of "" when none has one
		struct Sound { uf::stl::string filename; float volume = 1.0f, pitch = 1.0f; };
		uf::stl::string UF_API surfaceOf( pod::Graph& graph, int32_t materialID );
		// what its minified meshes keep (graph.metadata.minify: `normals`, octahedral, for what is lit by them rather than by its geometry's)
		inline uf::Mesh::Minify minifyOf( const pod::Graph& graph ) {
			uf::Mesh::Minify options;
			if ( graph.metadata.contains( "minify" ) && ext::json::isObject( graph.metadata["minify"] ) && graph.metadata["minify"].contains( "normals" ) ) options.normals = graph.metadata["minify"]["normals"].as<bool>( false ); // (read where it is: a const lookup of what is not there aborts)
			return options;
		}
		// a drawn mesh's collision model (its name in the storage), "" when it has none: a body of it is made of that
		uf::stl::string UF_API colliderOf( const pod::Graph& graph, const uf::stl::string& meshName );
		inline uf::stl::string colliderNameOf( const uf::stl::string& meshName ) { return meshName + "#collider"; }
		Sound UF_API soundOf( pod::Graph& graph, int32_t materialID, const uf::stl::string& event );
		// what moving bodies of graphs sound like by the physics' last collisions: each one its material's (a mesh's by the triangle it touched) impact as it
		// meets what it hits (hard or soft by how fast, as loud as that squared), and its scrape while it slides along it (rough or smooth by how fast, as
		// loud), from its entity; engine.audio.collisions says how fast
		void UF_API soundCollisions( pod::World& world );
		pod::Primitive UF_API getPrimitive( pod::Graph& graph, size_t id );
		pod::Instance UF_API getInstance( pod::Graph& graph, size_t id );
	}
}

namespace uf {
	namespace lightmap {
		// (a texel's light: RGBE, uf::quant::encodeRGBE / decodeRGBE)
		float UF_API level( const pod::LightLayers&, int32_t id );
		// source light styles 1 to 12 (0 is steady), brightness at a time
		float UF_API preset( int32_t style, double seconds );
		void UF_API composite( const pod::LightmapTile&, const pod::LightLayers&, uint8_t* out );
		// layers of the graph's atlases when saved: structure in `json`, pixels in `blob`
		bool UF_API pack( const pod::LightLayers& lights, const uf::stl::vector<uf::stl::string>& imageKeys, ext::json::Value& json, uf::stl::vector<uint8_t>& blob );
		bool UF_API unpack( ext::json::Value& json, const uf::stl::vector<uint8_t>& blob, const uf::stl::string& keyPrefix, pod::LightLayers& lights );
		// a baked page's texels no face drew (alpha 0: between charts, past a slanted edge) as the ones beside them that one did, `passes` texels out, so what
		// is drawn by a chart's edge is its own light
		void UF_API dilate( pod::Image& image, size_t passes );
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