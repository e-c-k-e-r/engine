#pragma once

#include <uf/utils/http/http.h>
#include <uf/engine/entity/entity.h>
#include <uf/utils/resolvable/resolvable.h>
#include <uf/utils/string/ext.h>
#include <uf/utils/hook/hook.h>
#include <uf/utils/memory/unordered_map.h>
#include <functional>
#include <mutex>

#include "payload.h"

namespace uf {
	namespace asset {
		typedef uf::Hooks::name_t callback_t;
		struct Job {
			typedef uf::stl::vector<Job> container_t;

			uf::asset::callback_t callback = "";
			uf::stl::string type = "";
			uf::asset::Payload payload = {};
		};
		struct Read {
			typedef uf::stl::unordered_map<uf::stl::string, uf::stl::vector<Read>> container_t;

			size_t offset;
			size_t length;
			uint8_t* dest;
			std::function<void()> callback;
			std::function<void(uf::stl::vector<uint8_t>&&)> callbackBuffered;
		};
		struct Stream {
			typedef uf::stl::unordered_map<uf::stl::string, uf::stl::vector<Stream>> container_t;

			size_t offset;
			size_t length;
			size_t chunkSize;
			std::function<bool(const uint8_t* data, size_t size, size_t fileOffset)> callback;
		};

		typedef pod::PointeredUserdata userdata_t;

		extern UF_API bool assertionLoad;
		extern UF_API bool asyncQueue;
		extern UF_API bool deferQueues;
		
		extern UF_API uf::stl::unordered_map<uf::stl::string, uf::asset::userdata_t> map;
		extern UF_API std::recursive_mutex mutex; // the map's: the async thread loads into it while the main thread reads it

		extern UF_API uf::Serializer metadata;
	
		uf::asset::Payload UF_API resolveToPayload( const uf::stl::string&, const uf::stl::string& = "" );
		bool UF_API isExpected( const uf::asset::Payload&, uf::asset::Type expected );

		// URL or file path
		void UF_API processQueue();
		void UF_API processIO();
		
		void UF_API processIO( const uf::asset::Read::container_t& pendingReads, bool async = uf::asset::asyncQueue, bool wait = false );
		void UF_API processIO( const uf::asset::Stream::container_t& pendingStreams, bool async = uf::asset::asyncQueue, bool wait = false );
		void UF_API processIO( const uf::asset::Read::container_t& pendingReads, const uf::asset::Stream::container_t& pendingStreams, bool async = uf::asset::asyncQueue, bool wait = false );

		void UF_API cache( const uf::asset::callback_t&, const uf::asset::Payload& );
		void UF_API load( const uf::asset::callback_t&, const uf::asset::Payload& );

		void UF_API read( const uf::stl::string& filename, size_t offset, size_t length, uint8_t* dest, std::function<void()> callback = {} );
		void UF_API read( const uf::stl::string& filename, size_t offset, size_t length, std::function<void(uf::stl::vector<uint8_t>&&)> callback );
		void UF_API stream( const uf::stl::string& filename, size_t offset, size_t length, size_t chunkSize, std::function<bool(const uint8_t* data, size_t size, size_t fileOffset)> callback );

		void UF_API read( uf::asset::Read::container_t& container, const uf::stl::string& filename, size_t offset, size_t length, uint8_t* dest, std::function<void()> callback = {} );
		void UF_API read( uf::asset::Read::container_t& container, const uf::stl::string& filename, size_t offset, size_t length, std::function<void(uf::stl::vector<uint8_t>&&)> callback );
		void UF_API stream( uf::asset::Stream::container_t& container, const uf::stl::string& filename, size_t offset, size_t length, size_t chunkSize, std::function<bool(const uint8_t* data, size_t size, size_t fileOffset)> callback );

		uf::stl::string UF_API cache( uf::asset::Payload& );
		uf::stl::string UF_API load( uf::asset::Payload& );

		bool has( const uf::stl::string& url );
		bool has( const uf::asset::Payload& payload );

		uf::asset::userdata_t& get( const uf::stl::string& url );
		uf::asset::userdata_t release( const uf::stl::string& url );
		void remove( const uf::stl::string& url );

		template<typename T>
		T& get( const uf::stl::string& url ) {
			std::lock_guard<std::recursive_mutex> lock( uf::asset::mutex );
			if ( !uf::asset::has( url ) ) {
				uf::asset::map[url] = uf::pointeredUserdata::create<T>();
			}

			return uf::pointeredUserdata::get<T>( uf::asset::map[url] );
		}
		template<typename T>
		T& get( uf::asset::Payload& payload ) {
			return payload.asComponent && payload.object ? uf::Entity::resolve( payload.object ).getComponent<T>() : uf::asset::get<T>( payload.filename );
		}

		template<typename T>
		T& add( const uf::stl::string& url ) {
			std::lock_guard<std::recursive_mutex> lock( uf::asset::mutex );
			uf::asset::map[url] = uf::pointeredUserdata::create<T>();
			return uf::asset::get<T>( url );
		}
		template<typename T>
		T& add( const uf::stl::string& url, const T& copy ) {
			std::lock_guard<std::recursive_mutex> lock( uf::asset::mutex );
			uf::asset::map[url] = uf::pointeredUserdata::create<T>( copy );
			return uf::asset::get<T>( url );
		}
	}
}

namespace pod {
	namespace payloads {
		typedef uf::asset::Payload assetLoad;
	}
}