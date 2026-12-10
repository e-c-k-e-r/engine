#pragma once

#include <uf/config.h>

#if UF_USE_VOLTA

#include <uf/utils/memory/string.h>
#include <uf/utils/audio/audio.h>
#include <functional>

namespace ext {
	namespace volta {
		// what a chat reply came to: its text, its first tool call, and why it ended
		struct UF_API Result {
			bool ok = false;
			uf::stl::string content, reasoning, tool, arguments, finish, error;
			int promptTokens = 0, cachedTokens = 0, completionTokens = 0;
			double ttft = 0.0, rate = 0.0;
		};

		// config is a volta_server launch config as json; loads on a thread of its own (models take a while)
		void UF_API initialize( const uf::stl::string& config );
		bool UF_API ready();
		uf::stl::string UF_API status();
		// an OpenAI chat-completions body; done is called on volta's thread
		uint64_t UF_API chat( const uf::stl::string& body, const std::function<void( const Result& )>& done );
		void UF_API cancel( uint64_t id );
		// a /v1/audio/speech body; done is called on volta's speech thread
		// speaker: its first line is sampled by a seed of the name and kept as its voice, which later lines use
		bool UF_API speak( const uf::stl::string& body, const std::function<void( bool ok, const pod::PCM& pcm, const uf::stl::string& error )>& done, const uf::stl::string& speaker = "" );
		// the agents' planner, chosen by the model (null until ready)
		void UF_API plan( bool enabled );
		void UF_API terminate();
	}
}

#endif
