// The ambient light of the place an object stands in (see common/ambient.slangh)
#include <uf/engine/graph/graph.h>
#include <uf/utils/math/quant.h>

void uf::graph::setAmbient( pod::Instance::Object& object, const pod::Vector3f cube[6] ) {
#if UF_ENV_DREAMCAST
	for ( size_t i = 0; i < 6; ++i ) object.ambient[i] = uf::quant::encodeRGBE( cube[i] );
#else
	for ( size_t i = 0; i < 6; ++i ) object.ambient[i] = { cube[i].x, cube[i].y, cube[i].z, 1.0f };
#endif
}
bool uf::graph::ambientOf( const pod::Instance::Object& object, pod::Vector3f cube[6] ) {
#if UF_ENV_DREAMCAST
	bool any = false;
	for ( size_t i = 0; i < 6; ++i ) { cube[i] = uf::quant::decodeRGBE( object.ambient[i] ); any = any || object.ambient[i] != 0; }
	return any;
#else
	if ( object.ambient[0].w == 0.0f ) return false;
	for ( size_t i = 0; i < 6; ++i ) cube[i] = { object.ambient[i].x, object.ambient[i].y, object.ambient[i].z };
	return true;
#endif
}

bool uf::graph::ambientFromMetadata( ext::json::Value& metadata, pod::Instance::Object& object ) {
	// `valve.ambient` is where graphs made before the key was the node's own have it
	ext::json::Value* cube = nullptr;
	if ( ext::json::isArray( metadata["ambient"] ) ) cube = &metadata["ambient"];
	else if ( ext::json::isObject( metadata["valve"] ) && ext::json::isArray( metadata["valve"]["ambient"] ) ) cube = &metadata["valve"]["ambient"];
	if ( !cube || cube->size() != 6 ) return false;

	pod::Vector3f colors[6];
	for ( size_t i = 0; i < 6; ++i ) {
		auto& color = (*cube)[i];
		if ( !ext::json::isArray( color ) || color.size() < 3 ) return false;
		colors[i] = { color[0].as<float>(), color[1].as<float>(), color[2].as<float>() };
	}
	uf::graph::setAmbient( object, colors );
	return true;
}

bool pod::AmbientProbes::sample( const pod::Vector3f& position, pod::Vector3f* cube, float radius ) const {
	if ( probes.empty() ) return false;
	radius = std::min( radius, cell );
	const int64_t cx = cellOf( position.x ), cy = cellOf( position.y ), cz = cellOf( position.z );
	pod::Vector3f sum[6] = {};
	float weights = 0.0f;
	for ( int64_t x = cx - 1; x <= cx + 1; ++x ) for ( int64_t y = cy - 1; y <= cy + 1; ++y ) for ( int64_t z = cz - 1; z <= cz + 1; ++z ) {
		auto it = grid.find( key( x, y, z ) );
		if ( it == grid.end() ) continue;
		for ( uint32_t index : it->second ) {
			const auto& probe = probes[index];
			const pod::Vector3f delta = probe.position - position;
			const float distance2 = uf::vector::dot( delta, delta );
			if ( distance2 > radius * radius ) continue;
			const float weight = 1.0f / ( 0.25f + distance2 );
			for ( size_t i = 0; i < 6; ++i ) sum[i] += probe.cube[i] * weight;
			weights += weight;
		}
	}
	if ( weights <= 0.0f ) return false;
	for ( size_t i = 0; i < 6; ++i ) cube[i] = sum[i] / weights;
	return true;
}

bool uf::graph::followAmbient( const pod::AmbientProbes& probes, const pod::Vector3f& position, pod::Vector3f& at, bool& valid, pod::Instance::Object& object, float step ) {
	if ( probes.empty() ) return false;
	if ( valid ) {
		const pod::Vector3f delta = position - at;
		if ( uf::vector::dot( delta, delta ) < step * step ) return false;
	}
	pod::Vector3f cube[6];
	if ( !probes.sample( position, cube ) ) return false;
	uf::graph::setAmbient( object, cube );
	at = position;
	valid = true;
	return true;
}

bool uf::graph::packAmbientProbes( const pod::AmbientProbes& probes, uf::stl::vector<uint8_t>& blob, uint32_t owner ) {
	if ( probes.empty() ) return false;
	static_assert( sizeof(pod::AmbientProbes::Probe) == 21 * sizeof(float), "a probe is its position and its cube, nothing else: it is saved as it is" );
	blob.clear();
	for ( size_t i = 0; i < probes.probes.size(); ++i ) {
		if ( owner != 0 && probes.ownerOf( i ) != owner ) continue;
		const auto* bytes = reinterpret_cast<const uint8_t*>( &probes.probes[i] );
		blob.insert( blob.end(), bytes, bytes + sizeof(pod::AmbientProbes::Probe) );
	}
	return !blob.empty();
}
bool uf::graph::unpackAmbientProbes( const uf::stl::vector<uint8_t>& blob, pod::AmbientProbes& probes, uint32_t owner ) {
	constexpr size_t size = sizeof(pod::AmbientProbes::Probe);
	if ( blob.empty() || blob.size() % size != 0 ) return false;
	for ( size_t at = 0; at < blob.size(); at += size ) {
		pod::AmbientProbes::Probe probe;
		std::memcpy( &probe, blob.data() + at, size );
		probes.add( probe.position, probe.cube, owner );
	}
	return true;
}
