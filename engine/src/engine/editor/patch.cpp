#include <uf/engine/editor/editor.h>
#include <uf/utils/io/fmt.h>

#include <cstring>

// the engine's JSON has comments and trailing commas, and a file is read by people: a value is changed where it is written, and a missing key is added after its object's last member, the rest left as it was
namespace {
	struct Member {
		uf::stl::string key;
		size_t keyStart = 0;
		size_t valueStart = 0;
		size_t valueEnd = 0;
	};
	struct Members {
		size_t open = 0;
		size_t close = 0;
		uf::stl::vector<Member> members;
	};

	struct Scanner {
		const uf::stl::string& s;
		size_t i = 0;

		// whitespace and comments
		void skip() {
			while ( i < s.size() ) {
				if ( std::isspace( (unsigned char) s[i] ) ) ++i;
				else if ( s[i] == '/' && i + 1 < s.size() && s[i + 1] == '/' ) { while ( i < s.size() && s[i] != '\n' ) ++i; }
				else if ( s[i] == '/' && i + 1 < s.size() && s[i + 1] == '*' ) { i += 2; while ( i + 1 < s.size() && !( s[i] == '*' && s[i + 1] == '/' ) ) ++i; i = std::min( s.size(), i + 2 ); }
				else break;
			}
		}
		bool string() {
			if ( i >= s.size() || s[i] != '"' ) return false;
			for ( ++i; i < s.size() && s[i] != '"'; ++i ) if ( s[i] == '\\' ) ++i;
			if ( i >= s.size() ) return false;
			++i;
			return true;
		}
		bool value() {
			skip();
			if ( i >= s.size() ) return false;
			const char c = s[i];
			if ( c == '"' ) return string();
			if ( c == '{' || c == '[' ) {
				const char close = c == '{' ? '}' : ']';
				for ( ++i;; ) {
					skip();
					if ( i >= s.size() ) return false;
					if ( s[i] == close ) { ++i; return true; }
					if ( c == '{' ) {
						if ( !string() ) return false;
						skip();
						if ( i >= s.size() || s[i] != ':' ) return false;
						++i;
					}
					if ( !value() ) return false;
					skip();
					if ( i < s.size() && s[i] == ',' ) ++i;
				}
			}
			const size_t start = i;
			while ( i < s.size() && !std::strchr( ",}] \t\r\n/", s[i] ) ) ++i;
			return i > start;
		}
		// the object at i, its members where they are
		bool object( Members& out ) {
			skip();
			if ( i >= s.size() || s[i] != '{' ) return false;
			out.open = i++;
			for (;;) {
				skip();
				if ( i >= s.size() ) return false;
				if ( s[i] == '}' ) { out.close = i++; return true; }
				Member member;
				member.keyStart = i;
				if ( !string() ) return false;
				member.key = s.substr( member.keyStart + 1, i - member.keyStart - 2 );
				skip();
				if ( i >= s.size() || s[i] != ':' ) return false;
				++i;
				skip();
				member.valueStart = i;
				if ( !value() ) return false;
				member.valueEnd = i;
				out.members.emplace_back( member );
				skip();
				if ( i < s.size() && s[i] == ',' ) ++i;
			}
		}
	};

	uf::stl::string quoted( const uf::stl::string& key ) {
		uf::stl::string out = "\"";
		for ( char c : key ) { if ( c == '"' || c == '\\' ) out += '\\'; out += c; }
		return out + "\"";
	}
	// `{ "a": { "b": value } }` for the keys from `from` on
	uf::stl::string nest( const uf::stl::vector<uf::stl::string>& path, size_t from, const uf::stl::string& value ) {
		if ( from >= path.size() ) return value;
		return "{ " + ::quoted( path[from] ) + ": " + ::nest( path, from + 1, value ) + " }";
	}
	// adds `"key": value` to the object, after its last member and in its layout
	void insert( uf::stl::string& text, const Members& object, const uf::stl::string& member ) {
		if ( object.members.empty() ) {
			text.replace( object.open + 1, object.close - object.open - 1, " " + member + " " );
			return;
		}
		const auto& last = object.members.back();
		const bool multiline = text.find( '\n', object.open ) < object.members.front().keyStart;
		// a comma after the last value (and before the brace or another comment) is already there
		Scanner after{ text, last.valueEnd };
		after.skip();
		const bool comma = after.i < text.size() && text[after.i] == ',';
		if ( !multiline ) {
			if ( comma ) text.insert( after.i + 1, " " + member + "," );
			else text.insert( last.valueEnd, ", " + member );
			return;
		}
		const size_t lineStart = text.rfind( '\n', last.keyStart ) == uf::stl::string::npos ? 0 : text.rfind( '\n', last.keyStart ) + 1;
		const uf::stl::string indent = text.substr( lineStart, last.keyStart - lineStart );
		// at the end of the last member's line, past a comment on it
		size_t lineEnd = text.find( '\n', comma ? after.i : last.valueEnd );
		if ( lineEnd == uf::stl::string::npos || lineEnd > object.close ) lineEnd = object.close;
		if ( lineEnd > 0 && text[lineEnd - 1] == '\r' ) --lineEnd;
		const uf::stl::string newline = text.find( "\r\n" ) != uf::stl::string::npos ? "\r\n" : "\n";
		text.insert( lineEnd, newline + indent + member + ( comma ? "," : "" ) );
		if ( !comma ) text.insert( last.valueEnd, "," );
	}
}

bool uf::editor::patch( uf::stl::string& text, const uf::stl::vector<uf::stl::string>& path, const uf::stl::string& value ) {
	if ( path.empty() ) return false;
	size_t at = 0;
	for ( size_t depth = 0; depth < path.size(); ++depth ) {
		Scanner scanner{ text, at };
		Members object;
		if ( !scanner.object( object ) ) return false;
		const Member* found = NULL;
		for ( const auto& member : object.members ) if ( member.key == path[depth] ) found = &member;
		if ( !found ) {
			::insert( text, object, ::quoted( path[depth] ) + ": " + ::nest( path, depth + 1, value ) );
			return true;
		}
		const bool last = depth + 1 == path.size();
		if ( last || text[found->valueStart] != '{' ) {
			text.replace( found->valueStart, found->valueEnd - found->valueStart, last ? value : ::nest( path, depth + 1, value ) );
			return true;
		}
		at = found->valueStart;
	}
	return false;
}

uf::stl::string uf::editor::dump( const ext::json::Value& value ) {
	if ( ext::json::isObject( value ) ) {
		uf::stl::string out;
		ext::json::forEach( value, [&]( const uf::stl::string& key, const ext::json::Value& member ) { out += ( out.empty() ? "" : ", " ) + ::quoted( key ) + ": " + uf::editor::dump( member ); } );
		return out.empty() ? "{}" : "{ " + out + " }";
	}
	if ( ext::json::isArray( value ) ) {
		uf::stl::string out;
		ext::json::forEach( value, [&]( const ext::json::Value& member ) { out += ( out.empty() ? "" : ", " ) + uf::editor::dump( member ); } );
		return out.empty() ? "[]" : "[ " + out + " ]";
	}
	// what a float says, not the double it was widened to (0.3, not 0.30000001192092896)
	if ( value.is<float>( true ) ) return FMT_FORMAT( "{}", value.as<float>() );
	return value.dump();
}
