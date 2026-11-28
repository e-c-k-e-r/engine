#include <uf/utils/math/physics/common.h>
#include <uf/utils/math/physics/broadphase/island.h>

namespace impl {
	struct UnionFind {
		uf::stl::vector<pod::BVH::index_t> parent;
		uf::stl::vector<pod::BVH::index_t> rank;

		UnionFind() = default;
		// (kept from step to step: it was two vectors of one entry per body, allocated again every step)
		void reset( pod::BVH::index_t n ) {
			parent.resize(n);
			rank.assign(n, 0);

			for ( auto i = 0; i < n; i++ )
				parent[i] = i;
		}

		pod::BVH::index_t find( pod::BVH::index_t x ) {
			if ( parent[x] != x ) parent[x] = find(parent[x]);
			return parent[x];
		}

		void unite( pod::BVH::index_t a, pod::BVH::index_t b ) {
			pod::BVH::index_t rootA = find(a);
			pod::BVH::index_t rootB = find(b);

			if ( rootA == rootB ) return;

			// union by rank
			if ( rank[rootA] < rank[rootB] ) parent[rootA] = rootB;
			else if ( rank[rootA] > rank[rootB] ) parent[rootB] = rootA;
			else {
				parent[rootB] = rootA;
				rank[rootA]++;
			}
		}
	};
}

// to-do: rewrite this, I'm pretty sure it's faulty
void impl::buildIslands( const pod::BVH::pairs_t& pairs, const uf::stl::vector<pod::PhysicsBody*>& bodies, const uf::stl::vector<pod::Constraint*>& constraints, uf::stl::vector<pod::Island>& islands ) {
	static thread_local UnionFind unionizer;
	unionizer.reset( bodies.size() );

	// Islands are reused from step to step: a body is (nearly) an island of its own and each has six vectors, so making them fresh every step was most of what the step allocated.
	// Last step's islands, buffers and all, go to a pool, and an island that is needed comes out of it emptied (its contact buffers kept for the manifolds of the next step).
	static thread_local uf::stl::vector<pod::Island> spare;
	for ( auto& island : islands ) spare.emplace_back( std::move( island ) );
	islands.clear();
	auto makeIsland = [&]() -> pod::Island& {
		if ( spare.empty() ) return islands.emplace_back();
		auto& island = islands.emplace_back( std::move( spare.back() ) );
		spare.pop_back();
		for ( auto& manifold : island.manifolds ) { manifold.points.clear(); island.spareContacts.emplace_back( std::move( manifold.points ) ); }
		island.manifolds.clear(); island.indices.clear(); island.pairs.clear(); island.constraints.clear(); island.active.clear(); island.events.clear();
		island.awake = true;
		return island;
	};

	// map bodies to indices; only constraints look bodies up, and most scenes have none, so this is not built (a node allocation per body) every step unless needed
	typedef uf::stl::unordered_map<pod::PhysicsBody*, pod::BVH::index_t> bodyMap_t;
	STATIC_THREAD_LOCAL(bodyMap_t, bodyToIndex);
	if ( !constraints.empty() ) {
		bodyToIndex.reserve( bodies.size() );
		for ( pod::BVH::index_t i = 0; i < bodies.size(); i++ ) bodyToIndex[bodies[i]] = i;
	}

	// union all pairs
	for ( auto& [a, b] : pairs ) {
		if ( bodies[a]->inverseMass != 0.0f && bodies[b]->inverseMass != 0.0f ) {
			unionizer.unite(a, b);
		}
	}

	for ( auto* constraint : constraints ) {
		auto itA = bodyToIndex.find(constraint->a);
		auto itB = bodyToIndex.find(constraint->b);

		if (itA != bodyToIndex.end() && itB != bodyToIndex.end()) {
			if ( constraint->a->inverseMass != 0.0f && constraint->b->inverseMass != 0.0f ) {
				unionizer.unite(itA->second, itB->second);
			}
		}
	}

	// the bodies of a compound (several colliders on one entity) share the entity's transform, which the solver writes: whatever touches them they have to be one island, or
	// two island tasks run in parallel on the same transform (TSAN found it: a write in the position solver against a read in the friction setup)
	bool compound = false;
	for ( auto* body : bodies ) if ( body->next && body->inverseMass != 0.0f ) { compound = true; break; }
	if ( compound ) {
		if ( constraints.empty() ) {
			bodyToIndex.reserve( bodies.size() );
			for ( pod::BVH::index_t i = 0; i < bodies.size(); i++ ) bodyToIndex[bodies[i]] = i;
		}
		for ( pod::BVH::index_t i = 0; i < bodies.size(); i++ ) {
			if ( !bodies[i]->next || bodies[i]->inverseMass == 0.0f ) continue;
			auto next = bodyToIndex.find( bodies[i]->next );
			if ( next != bodyToIndex.end() && bodies[next->second]->inverseMass != 0.0f ) unionizer.unite( i, next->second );
		}
	}

	// map root to island index (a root is a body index, so a flat table; NONE = no island for that root)
	constexpr pod::BVH::index_t NONE = (pod::BVH::index_t) -1;
	STATIC_THREAD_LOCAL(uf::stl::vector<pod::BVH::index_t>, rootToIsland);
	rootToIsland.assign( bodies.size(), NONE );

	islands.reserve(bodies.size());

	for ( auto i = 0; i < bodies.size(); i++ ) {
		if ( bodies[i]->inverseMass == 0.0f ) continue;

		pod::BVH::index_t root = unionizer.find(i);

		if ( rootToIsland[root] == NONE ) {
			rootToIsland[root] = (pod::BVH::index_t) islands.size();
			makeIsland();
		}

		islands[rootToIsland[root]].indices.emplace_back( i );
	}

	// islands that a moving kinematic body (a door, a lift) touches cannot go to sleep: it would have to wake what it carries or pushes again on the very next step
	STATIC_THREAD_LOCAL(uf::stl::vector<uint8_t>, pinned);
	pinned.assign( islands.size(), 0 );

	// collect pairs per island
	for ( auto& [a, b] : pairs ) {
		// do not insert these pairs if they're non-colliding
		if ( !impl::shouldCollide( *bodies[a], *bodies[b] ) ) continue;

		// just in case
		pod::BVH::index_t dynamicIndex = bodies[a]->inverseMass == 0.0f ? b : a;
		if ( bodies[a]->inverseMass == 0.0f && bodies[b]->inverseMass == 0.0f ) continue;

		pod::BVH::index_t root = unionizer.find(dynamicIndex);
		if ( rootToIsland[root] != NONE ) {
			pod::BVH::index_t islandID = rootToIsland[root];

			islands[islandID].pairs.emplace_back(a, b);
			if ( bodies[a]->activity.kinematic || bodies[b]->activity.kinematic ) pinned[islandID] = 1;

			// wake the dynamic body if the other body is dynamic and awake
			// (static bodies are always awake and must not keep waking sleeping dynamics, but one that is moving - a door, a lift - does have to wake what it runs into)
			bool aDynamic = bodies[a]->inverseMass != 0.0f || bodies[a]->activity.kinematic;
			bool bDynamic = bodies[b]->inverseMass != 0.0f || bodies[b]->activity.kinematic;
			if ( (aDynamic && bodies[a]->activity.awake) || (bDynamic && bodies[b]->activity.awake) ) {
				impl::wakeBody( *bodies[dynamicIndex] );
			}
		}
	}

	for ( auto* constraint : constraints ) {
		auto itA = bodyToIndex.find(constraint->a);
		auto itB = bodyToIndex.find(constraint->b);
		if ( itA == bodyToIndex.end() || itB == bodyToIndex.end() ) continue;

		// statics are never unioned, so look up the island through the dynamic body
		if ( constraint->a->inverseMass == 0.0f && constraint->b->inverseMass == 0.0f ) continue;
		pod::BVH::index_t dynamicIndex = (constraint->a->inverseMass != 0.0f) ? itA->second : itB->second;

		pod::BVH::index_t root = unionizer.find(dynamicIndex);
		if ( rootToIsland[root] != NONE ) {
			pod::BVH::index_t islandID = rootToIsland[root];
			islands[islandID].constraints.emplace_back(constraint);

			// wake bodies if connected by a constraint and a dynamic one is awake
			bool aDynamic = constraint->a->inverseMass != 0.0f;
			bool bDynamic = constraint->b->inverseMass != 0.0f;
			if ( (aDynamic && constraint->a->activity.awake) || (bDynamic && constraint->b->activity.awake) ) {
				if ( aDynamic ) impl::wakeBody( *constraint->a );
				if ( bDynamic ) impl::wakeBody( *constraint->b );
			}
		}
	}

	// update islands: an island is asleep or awake as a whole
	//  - something awake touches something asleep: all of it is awake (and the sleepers start their timers again)
	//  - everything is awake and has been still for the sleep time (and nothing in it may not sleep, nothing kinematic is moving it): all of it goes to sleep together
	size_t kept = 0;
	for ( size_t islandID = 0; islandID < islands.size(); ++islandID ) {
		auto& island = islands[islandID];
		bool anyAwake = false, anyAsleep = false, canSleep = !pinned[islandID];
		for ( auto idx : island.indices ) {
			auto& body = *bodies[idx];
			if ( !body.activity.awake ) { anyAsleep = true; continue; }
			anyAwake = true;
			if ( !body.activity.allowSleep || body.activity.sleepTimer < pod::Activity::sleepThreshold ) canSleep = false;
		}

		if ( anyAwake && anyAsleep ) {
			for ( auto idx : island.indices ) impl::wakeBody( *bodies[idx] );
			island.awake = true;
		} else if ( anyAwake && canSleep ) {
			for ( auto idx : island.indices ) impl::sleepBody( *bodies[idx] );
			island.awake = false;
		} else {
			island.awake = anyAwake;
		}

		// a sleeping island is dropped (compacted in place: erasing from the middle of the vector one at a time is quadratic when many sleep)
		if ( !island.awake ) continue;
		if ( kept != islandID ) std::swap( islands[kept], island ); // (swapped, so the buffers of the dropped ones are not freed: they go to the pool)
		++kept;
	}
	for ( size_t i = kept; i < islands.size(); ++i ) spare.emplace_back( std::move( islands[i] ) );
	islands.resize( kept );
}