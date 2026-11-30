#pragma once
#if UF_USE_LGS
#include <uf/config.h>
#include <uf/engine/graph/graph.h>

namespace ext {
	namespace lgs {
		// the joints of a creature's model (the models of "LGMM" are in the space of each segment's joint): where each is with none of them turned, as its .cal file says, and the joint each one hangs from
		struct UF_API Skeleton {
			uf::stl::vector<int32_t> ids; // the game's joint ids: the place of one in it is what the vertices' joints say. The joints themselves first, in order of id, then the knots of the stretchy ones
			uf::stl::vector<int32_t> parents; // a place in `ids`, -1 for the joints the model itself hangs from
			uf::stl::vector<pod::Vector3f> positions; // in the game's space and units
			// 1 for a joint. A stretchy joint (a knee, an elbow) has two more, knots of the same id, place and parent that turn by a third and two thirds of what it does: the game turns a vertex of such a segment by that fraction of the joint's rotation, a blend of two
			// bones is off by up to 5 cm of it, and of the knots next to the vertex by 7 mm
			uf::stl::vector<float> fractions;
			inline bool empty() const { return ids.empty(); }
		};

		// `skeleton`, if given, is filled for a model that has one
		bool UF_API loadBin( pod::Graph& graph, const uf::stl::string& filename, Skeleton* skeleton = NULL );
	}
}
#endif