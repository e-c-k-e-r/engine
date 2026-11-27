#pragma once

#include "./structs.h"
#include <uf/ext/json/json.h>

namespace uf {
	namespace physics {
		// the physics material (and damping) of a body from its "physics" metadata: friction (static), dynamicFriction, rollingFriction, spinningFriction, restitution, frictionCombine / restitutionCombine
		// ("average" | "min" | "multiply" | "max"), linearDamping, angularDamping, allowSleep. Whatever is not there keeps what the body has.
		inline pod::CombineMode combineMode( ext::json::Value& value, pod::CombineMode fallback ) {
			if ( !value.is<uf::stl::string>() ) return fallback;
			auto name = value.as<uf::stl::string>();
			for ( auto& c : name ) c = (char) std::tolower( (unsigned char) c );
			if ( name == "average" ) return pod::CombineMode::AVERAGE;
			if ( name == "min" ) return pod::CombineMode::MIN;
			if ( name == "multiply" ) return pod::CombineMode::MULTIPLY;
			if ( name == "max" ) return pod::CombineMode::MAX;
			return fallback;
		}
		inline void configureMaterial( pod::PhysicsBody& body, ext::json::Value& json ) {
			auto& material = body.material;
			material.staticFriction = json["friction"].as( material.staticFriction );
			material.dynamicFriction = json["dynamicFriction"].as( material.dynamicFriction );
			material.rollingFriction = json["rollingFriction"].as( material.rollingFriction );
			material.spinningFriction = json["spinningFriction"].as( material.spinningFriction );
			material.restitution = json["restitution"].as( material.restitution );
			material.frictionCombine = combineMode( json["frictionCombine"], material.frictionCombine );
			material.restitutionCombine = combineMode( json["restitutionCombine"], material.restitutionCombine );
			body.linearDamping = json["linearDamping"].as( body.linearDamping );
			body.angularDamping = json["angularDamping"].as( body.angularDamping );
		}
	}
}
