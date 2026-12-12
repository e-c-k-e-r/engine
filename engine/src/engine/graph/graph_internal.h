#pragma once


#include <uf/engine/graph/graph.h>
#include <uf/utils/image/image.h>

#include <limits>
#include <utility>

namespace graphdetail {
	constexpr int32_t OBJECT_GIVEN_BACK = uf::graph::OBJECT_GIVEN_BACK;

	struct TextureDescriptor {
		bool srgb = false;
		size_t layers = 1;
		size_t references = 0;
		bool cube = false;
		uint8_t level = 255;
	};

	bool releaseNode( pod::Graph& graph, pod::Node& node, bool say );

	void convertLightmap( pod::Image& image );
	uf::stl::string keyedID( size_t id );
	size_t allocateObjectID( pod::Graph::Storage& storage );
	size_t allocateJointID( pod::Graph::Storage& storage, const uf::stl::string& name );
	void resetBuffers( uf::renderer::Shader& shader );
	bool bindTextures( pod::Graph& graph, uf::renderer::Graphic& graphic );
	void bindShaders( pod::Graph& graph, uf::Object& entity, uf::Mesh& mesh, uf::stl::vector<pod::Primitive>& primitives );
	void bindBuffers( pod::Graph& graph, uf::renderer::Graphic& graphic, uf::Mesh& mesh );
	void bindAddresses( pod::Graph& graph, uf::renderer::Graphic& graphic, uf::Mesh& mesh, uf::stl::vector<pod::Primitive>& primitives );

	// place of an image among its own kind (2D or cube), which is a texture's `index`
	int32_t placeAmongKind( pod::Graph::Storage& storage, const uf::stl::string& image );
	size_t imageSlots( pod::Graph::Storage& storage, uint32_t viewType );
	// where a new image goes: a given-back place of its kind, else after the last
	pod::ImageTexture& putImage( pod::Graph::Storage& storage, const uf::stl::string& name, const uf::renderer::Texture& kind );

	void widenIndices( uf::Mesh& mesh );

	// skins of a cache, in order; a skin that more than one node has is written once for each so a name can repeat
	// the first is read; a later one in its place would free the matrices that the first's read is for
	void decodeSkins( ext::json::Value& skins, pod::Graph& graph, const uf::stl::string& key );

	void handOverPending( pod::Graph::Storage& storage );
	void forgetPending( pod::Graph::Storage& storage );
	size_t pendingHandOvers( pod::Graph::Storage& storage );

	struct Spans {
		uf::stl::vector<std::pair<size_t, size_t>> list;
		void add( size_t offset, size_t length );
		void join( size_t gap );
		bool empty() const { return list.empty(); }
		void clear() { list.clear(); }
	};

	// room one key of `storage.primitives` has in the flat arrays: `drawCap` draws, `rowCap` instances
	struct LayoutGroup {
		uf::stl::string key;
		uint32_t draws = 0, count = 0;
		uint32_t drawCap = 0, rowCap = 0;
		uint32_t draw0 = 0, row0 = 0;
		uf::stl::vector<uint32_t> dynamicRows, dynamicTriangles;
	};

	struct Layout {
		uf::stl::vector<LayoutGroup> groups;
		uf::stl::vector<pod::Instance> instances;
		uf::stl::vector<pod::Instance::Addresses> addresses;
		uf::stl::vector<pod::DrawCommand> drawCommands;
		uf::stl::vector<pod::LODMetadata> lodMetadata;
		uf::stl::vector<uint32_t> emitterTriangles;
		uf::stl::vector<uint32_t> dynamicInstances, dynamicTriangles;
		Spans instanceSpans, addressSpans, commandSpans, lodSpans; // what changed in each since it was sent
		uf::stl::vector<uint32_t> sendIndirect;
		uf::stl::vector<pod::Material> materials;
		uf::stl::vector<pod::Texture> textures;
		uf::stl::vector<uint8_t> emitters;
		bool uploaded = false;
		// what was said to have changed (uf::graph::touch), under the layout mutex
		uf::stl::unordered_set<uf::stl::string> touched;
		bool touchedAll = false;
		uf::stl::unordered_set<uint32_t> rewrite;
		uf::stl::vector<uint64_t> bound;
		uf::stl::unordered_set<uint32_t> hidden;
		// meshes not resident (uf/engine/graph/residency.h) by key: 1 evicted, 2 loading, absent is resident
		// plus objects asked to be shown while their mesh wasn't, shown when it is
		uf::stl::unordered_map<uf::stl::string, uint8_t> meshes;
		uf::stl::unordered_set<uint32_t> wanted;
		// graphics of evicted meshes, kept until the frames that may use them are done
		struct Buried { uint64_t frame = 0; pod::PointeredUserdata graphic; };
		uf::stl::vector<Buried> graveyard;
		~Layout();
	};
	void meshArrived( pod::Graph& graph, int32_t meshID );
	// destroys graphics given up `graveyardFrames` ago or more (all when `all`)
	void sweepGraveyard( pod::Graph::Storage& storage, bool all = false );

	Layout& layoutOf( pod::Graph::Storage& storage ); // made when it is first asked for
	void touchKey( Layout& layout, const uf::stl::string& key );
	void rewriteSets( pod::Graph& graph, const pod::Node& node );
	void rewriteSets( pod::Graph::Storage& storage );
	// shaders that alias a storage buffer remade for more are given the new one and their sets written again
	// true if one was remade since the last look (the first look is of every graphic and says false)
	bool rebindBuffers( pod::Graph::Storage& storage );
	// lays out changed draws: arrays, flattened primitives, draw commands; storage is locked
	void refreshLayout( pod::Graph::Storage& storage, Layout& layout );
	bool sendLayout( pod::Graph::Storage& storage, Layout& layout );
	// Gives the draw commands of the places that changed to the graphics that draw them
	void sendIndirect( pod::Graph::Storage& storage, Layout& layout );
	// send only what differs from `held`, or all when `known` is false or the size changed
	bool sendDifferences( uf::renderer::Buffer& buffer, const void* held, size_t heldBytes, const void* fresh, size_t bytes, bool known );
	template<typename T>
	bool sendDifferences( uf::renderer::Buffer& buffer, uf::stl::vector<T>& held, const uf::stl::vector<T>& fresh, bool known ) {
		const bool made = sendDifferences( buffer, held.data(), held.size() * sizeof(T), fresh.data(), fresh.size() * sizeof(T), known );
		held = fresh;
		return made;
	}
}
