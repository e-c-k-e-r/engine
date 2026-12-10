#pragma once

// what an agent of a town decides: code that needs no model, and a registry a model can pick from instead
// memory, needs, actions; nothing here is the engine's, the world is the Context the caller fills in
#include <uf/config.h>
#include <uf/utils/memory/string.h>
#include <uf/utils/memory/vector.h>
#include <uf/utils/memory/unordered_map.h>
#include <uf/utils/serialize/serializer.h>

#include <functional>

namespace uf {
	namespace agent {
		struct UF_API Record {
			double time = 0.0; // the town's time, in hours since it began
			uf::stl::string kind;
			uf::stl::string place, subject; // where, and of whom ("" for none)
			float importance = 0.5f; // 0 to 1
			uf::stl::string text;
		};
		struct UF_API Recall { uf::stl::string place, subject, kind; };
		class UF_API Memory {
		public:
			explicit Memory( size_t capacity = 48 ) : m_capacity( capacity ) {}
			// a record; the one least worth keeping (at `now`) is let go of when it is full
			void add( const Record& record, double now );
			// at most `count` records, best first: recent (halves each `halfLife` hours), important, relevant
			uf::stl::vector<Record> recall( const Recall& about, double now, size_t count, double halfLife = 12.0 ) const;
			size_t size() const { return m_records.size(); }
			const uf::stl::vector<Record>& records() const { return m_records; }
		private:
			static float worth( const Record& record, const Recall& about, double now, double halfLife );
			size_t m_capacity;
			uf::stl::vector<Record> m_records;
		};

		class UF_API Needs {
		public:
			// a need grows by `rate` an hour (to 1)
			void define( const uf::stl::string& name, float rate, float value = 0.0f );
			void step( double hours );
			void setRate( const uf::stl::string& name, float rate );
			void satisfy( const uf::stl::string& name, float amount );
			float get( const uf::stl::string& name ) const;
			const uf::stl::vector<uf::stl::string>& names() const { return m_names; }
		private:
			uf::stl::vector<uf::stl::string> m_names;
			uf::stl::unordered_map<uf::stl::string, std::pair<float, float>> m_values; // the value and the rate
		};

		// weights about 1: company, tiring, shop, curiosity, routine. persona is words
		struct UF_API Traits {
			float sociable = 1.0f, hardy = 1.0f, errands = 1.0f, curious = 1.0f, diligent = 1.0f;
			uf::stl::string persona;
			// weights from a number, so the same number is the same character
			static Traits fromSeed( uint32_t seed );
			// the ones that are far from 1, in words ("sociable, not very diligent"), for a model
			uf::stl::string describe() const;
		};

		struct UF_API Other { uf::stl::string name, place; float affinity = 0.0f; };

		// What an action can see of the world, and do to it: the caller's
		struct UF_API Context {
			double time = 0.0; // hours since the town began
			float hour = 12.0f; // of the day, 0 to 24
			uf::stl::string name, place, home;
			uf::stl::string routine;
			uf::stl::vector<uf::stl::string> places; // the places that it can go to
			uf::stl::vector<Other> nearby;
			Traits traits;
			Needs* needs = NULL;
			Memory* memory = NULL;
			std::function<bool( const uf::stl::string& place )> goTo; // false when there is no way
			std::function<void( const uf::stl::string& to, const uf::stl::string& words )> say;
			std::function<bool( const uf::stl::string& what )> settle;
			std::function<float()> random;
		};

		typedef uf::stl::unordered_map<uf::stl::string, uf::stl::string> Args;
		struct UF_API Param {
			enum Type { PLACE, AGENT, TEXT } type = PLACE;
			uf::stl::string name, description;
		};
		struct UF_API Action {
			uf::stl::string name, description;
			uf::stl::vector<Param> params;
			std::function<bool( const Context& )> possible;
			std::function<uf::stl::vector<uf::stl::string>( const Context&, const Param& )> values;
			std::function<uf::stl::string( const Context&, const Args& )> compose;
			std::function<float( const Context&, const Args& )> utility;
			std::function<bool( Context&, const Args& )> execute;
			std::function<void( Context&, const Args& )> arrive;
		};

		struct UF_API Choice { const Action* action = NULL; Args args; float utility = 0.0f; };
		class UF_API Registry {
		public:
			void add( const Action& action );
			const Action* find( const uf::stl::string& name ) const;
			const uf::stl::vector<Action>& actions() const { return m_actions; }
			// every possible action with each parameter value and its utility, most first
			uf::stl::vector<Choice> candidates( const Context& context ) const;
			// the code's pick: most utility with `noise` of it, nothing at or under `floor`
			Choice choose( const Context& context, float noise = 0.05f, float floor = 0.0f ) const;
			uf::Serializer tools( const Context& context ) const;
			bool invoke( const uf::stl::string& name, const uf::Serializer& arguments, Context& context, uf::stl::string& error, Args* used = NULL ) const;
			// what the code's pick would do
			bool run( const Choice& choice, Context& context ) const;
		private:
			uf::stl::vector<Action> m_actions;
		};

		// an agent's state: what it remembers, needs, and has decided
		struct UF_API Decision { double time = 0.0; uf::stl::string source, action; Args args; float utility = 0.0f; };
		class UF_API Brain {
		public:
			Memory memory;
			Needs needs;
			Traits traits;
			uf::stl::vector<Decision> log; // the last `logLimit`
			size_t logLimit = 64;
			Brain();
			void note( const Decision& decision );
			// what it is like (the rates that its needs grow at are of it)
			void setTraits( const Traits& traits );
			bool act( const Registry& registry, const Choice& choice, Context& context, const uf::stl::string& source = "code" );
			bool actAs( const Registry& registry, const uf::stl::string& name, const uf::Serializer& arguments, Context& context, uf::stl::string& error, const uf::stl::string& source = "model" );
			void arrive( const Registry& registry, Context& context );
			bool travelling() const { return !m_action.empty(); }
			// what a model is told: where it is, the hour, needs, who is near, what it recalls
			uf::stl::string summary( const Context& context, size_t recalled = 6 ) const;
		private:
			uf::stl::string m_action;
			Args m_args;
		};

		// what chooses when it isn't the code: a model, may not answer. `poll` false until the reply is in
		struct UF_API Request { uf::stl::string agent, summary; uf::Serializer tools; };
		struct UF_API Reply { bool ok = false; uf::stl::string action, error; uf::Serializer arguments; };
		class UF_API Planner {
		public:
			virtual ~Planner() = default;
			virtual uint64_t submit( const Request& request ) = 0;
			virtual bool poll( uint64_t id, Reply& reply ) = 0;
			virtual void cancel( uint64_t id ) {}
		};
		class UF_API QueuePlanner : public Planner {
		public:
			uint64_t submit( const Request& request ) override;
			bool poll( uint64_t id, Reply& reply ) override;
			void cancel( uint64_t id ) override;
			// the ones not answered
			const uf::stl::vector<std::pair<uint64_t, Request>>& pending() const { return m_pending; }
			bool reply( uint64_t id, const Reply& reply );
		private:
			uint64_t m_next = 1;
			uf::stl::vector<std::pair<uint64_t, Request>> m_pending;
			uf::stl::vector<std::pair<uint64_t, Reply>> m_replies;
		};
		// planner for model-picked agents, not owned, none means code picks
		UF_API Planner* planner();
		UF_API void setPlanner( Planner* planner );
		// the console's queue planner; null when the planner is another
		UF_API QueuePlanner* queue( bool install = false );

		// The actions that a town's agent has: go_to(place), go_home, rest, visit_shop, chat(agent, words)
		UF_API const Registry& standard();
	}
}
