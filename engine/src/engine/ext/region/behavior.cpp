#include "behavior.h"
#include "./chunk/behavior.h"

#include <uf/utils/hook/hook.h>
#include <uf/utils/time/time.h>
#include <uf/utils/serialize/serializer.h>
#include <uf/utils/userdata/userdata.h>
#include <uf/utils/window/window.h>
#include <uf/utils/window/payloads.h>
#include <uf/utils/camera/camera.h>
#include <uf/utils/audio/audio.h>
#include <uf/ext/openvr/openvr.h>
#include <uf/engine/graph/graph.h>
#include <uf/engine/asset/asset.h>
#include <uf/utils/math/physics.h>
#include <uf/spec/controller/controller.h>
#include <uf/utils/graphic/graphic.h>
#include <uf/utils/io/inputs.h>

#include <sstream>


UF_BEHAVIOR_REGISTER_CPP(ext::RegionBehavior)
UF_BEHAVIOR_TRAITS_CPP(ext::RegionBehavior, ticks = true, renders = false, thread = "")
#define this (&self)

namespace {
	uf::region::Viewpoint viewpointOf( uf::Object& self ) {
		auto& controller = uf::scene::getCurrentScene().getController();
		uf::region::Viewpoint viewpoint;
		viewpoint.position = uf::transform::flatten( controller.getComponent<pod::Transform<>>() ).position - uf::transform::flatten( this->getComponent<pod::Transform<>>() ).position;
		return viewpoint;
	}
	uf::region::Grid gridOf( const ext::RegionBehavior::Metadata& metadata ) {
		uf::region::Grid grid;
		grid.size = { (float) metadata.settings.chunkSize.x, (float) metadata.settings.chunkSize.y, (float) metadata.settings.chunkSize.z };
		return grid;
	}

	// What a chunk is made of: an entity that is a child of the region, which says it is there at once
	struct ChunkProvider : uf::region::Provider {
		uf::Object& self;
		ext::RegionBehavior::Metadata& metadata;
		ChunkProvider( uf::Object& self, ext::RegionBehavior::Metadata& metadata ) : self( self ), metadata( metadata ) {}

		void load( uf::region::Id id ) override {
			if ( metadata.chunks.count( id ) > 0 ) { metadata.streamer.loaded( id ); return; }
			const auto grid = gridOf( metadata );
			const pod::Vector3i index = grid.cell( metadata.map.at( id ).key );

			auto& child = this->loadChild("/region-chunk.json", false);
			auto& serializer = child.getComponent<uf::Serializer>();
			auto& chunkTransform = child.getComponent<pod::Transform<>>();

			serializer["region"]["index"] = uf::vector::encode( index );
			chunkTransform.position = index * metadata.settings.chunkSize;
			child.initialize();
			metadata.chunks[id] = child.getUid();
			metadata.streamer.loaded( id );

			UF_MSG_DEBUG_IN(Scene, "Generated chunk: {} ({})", uf::vector::toString( index ), child.getUid());
		}
		void unload( uf::region::Id id ) override {
			auto found = metadata.chunks.find( id );
			if ( found != metadata.chunks.end() ) {
				const auto uid = found->second;
				metadata.chunks.erase( found );
				auto* child = uf::Entity::find( uid ); // already gone: only the entry was left
				if ( child ) child->queueDeletion();
				UF_MSG_DEBUG_IN(Scene, "Degenerated chunk: {} ({})", uf::vector::toString( grid( id ) ), uid);
			}
			metadata.streamer.unloaded( id );
		}
		pod::Vector3i grid( uf::region::Id id ) const { return gridOf( metadata ).cell( metadata.map.at( id ).key ); }
	};

	// one look: wanted cells are loaded, chunks that are there and not wanted let go
	// a chunk freed without the region (its entity is gone) is forgotten and remade when wanted
	void update( uf::Object& self ) {
		auto& metadata = this->getComponent<ext::RegionBehavior::Metadata>();

		uf::stl::vector<uf::region::Id> lost;
		for ( auto& pair : metadata.chunks ) if ( !uf::Entity::find( pair.second ) ) lost.emplace_back( pair.first );
		for ( auto id : lost ) { metadata.chunks.erase( id ); metadata.streamer.forget( id ); }

		const auto grid = gridOf( metadata );
		const auto viewpoint = viewpointOf( self );
		const pod::Vector3f reach = { (float) metadata.settings.chunkRange.x * metadata.settings.chunkSize.x, (float) metadata.settings.chunkRange.y * metadata.settings.chunkSize.y, (float) metadata.settings.chunkRange.z * metadata.settings.chunkSize.z };
		metadata.streamer.settings.load = 1.0f;
		metadata.streamer.settings.keep = std::max( metadata.settings.keep, 1.0f );
		metadata.streamer.settings.maxLoads = metadata.settings.budget;

		uf::stl::vector<uf::region::Score> scores;
		uf::region::scoreGrid( metadata.map, grid, { viewpoint }, reach, metadata.streamer.settings.keep, scores );
		ChunkProvider provider( self, metadata );
		auto plan = metadata.streamer.update( scores, provider );

		metadata.last.pending = plan.more;
		metadata.last.controllerCell = grid.cellOf( viewpoint.position );
		metadata.last.checkTime = uf::physics::time::current + ( plan.more ? 0.0f : metadata.settings.cooldown );
	}
}

void ext::RegionBehavior::initialize( uf::Object& self ) {
	auto& metadata = this->getComponent<ext::RegionBehavior::Metadata>();
	auto& metadataJson = this->getComponent<uf::Serializer>();

	UF_BEHAVIOR_METADATA_BIND_SERIALIZER_HOOKS(metadata, metadataJson);

	this->addHook( "region:GenerateChunks.%UID%", [&](){
		::update( self );
	});
	this->addHook( "region:DegenerateChunks.%UID%", [&](){
		::update( self );
	});
	this->addHook( "region:Update.%UID%", [&](){
		::update( self );
	});

	this->addHook( "controller:Ready", [&](ext::json::Value& payload){
		metadata.ready = true;
		UF_MSG_DEBUG_IN(Scene, "READY");
		this->queueHook( "region:GenerateChunks.%UID%" );
	});
}
void ext::RegionBehavior::tick( uf::Object& self ) {
	auto& metadata = this->getComponent<ext::RegionBehavior::Metadata>();
	
	if ( !metadata.ready ) return;
	if ( metadata.last.checkTime >= 0 && metadata.last.checkTime >= uf::physics::time::current ) return;

	// controller moved cells, look again
	const auto cell = gridOf( metadata ).cellOf( viewpointOf( self ).position );
	if ( cell != metadata.last.controllerCell || metadata.last.pending || metadata.streamer.held().empty() ) ::update( self );
}
void ext::RegionBehavior::render( uf::Object& self ){}
void ext::RegionBehavior::destroy( uf::Object& self ){
	auto& metadata = this->getComponent<ext::RegionBehavior::Metadata>();
	ChunkProvider provider( self, metadata );
	uf::stl::vector<uf::region::Id> ids; // unload erases from the map
	for ( auto& pair : metadata.chunks ) ids.emplace_back( pair.first );
	for ( auto id : ids ) provider.unload( id );
	metadata.chunks.clear();
}
void ext::RegionBehavior::Metadata::serialize( uf::Object& self, uf::Serializer& serializer ){
	serializer["region"]["range"] = uf::vector::encode( /*this->*/settings.chunkRange );
	serializer["region"]["size"] = uf::vector::encode( /*this->*/settings.chunkSize );
	serializer["region"]["cooldown"] = /*this->*/settings.cooldown;
	serializer["region"]["keep"] = /*this->*/settings.keep;
	serializer["region"]["budget"] = /*this->*/settings.budget;
}
void ext::RegionBehavior::Metadata::deserialize( uf::Object& self, uf::Serializer& serializer ){
	/*this->*/settings.chunkRange = uf::vector::decode( serializer["region"]["range"], /*this->*/settings.chunkRange );
	/*this->*/settings.chunkSize = uf::vector::decode( serializer["region"]["size"], /*this->*/settings.chunkSize );
	/*this->*/settings.cooldown = serializer["region"]["cooldown"].as( /*this->*/settings.cooldown );
	/*this->*/settings.keep = serializer["region"]["keep"].as( /*this->*/settings.keep );
	/*this->*/settings.budget = serializer["region"]["budget"].as( /*this->*/settings.budget );
}
#undef this
