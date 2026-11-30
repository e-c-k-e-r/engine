#if UF_USE_VALVE
#include <uf/ext/valve/keyvalues.h>
#include <cctype>
#include <cstring>

namespace {
	bool equalsAnyCase( const uf::stl::string& a, const uf::stl::string& b ) {
		if ( a.size() != b.size() ) return false;
		for ( size_t i = 0; i < a.size(); ++i ) if ( std::tolower( (unsigned char) a[i] ) != std::tolower( (unsigned char) b[i] ) ) return false;
		return true;
	}

	enum class Token { END, OPEN, CLOSE, STRING, CONDITION };

	struct Reader {
		const char* at;
		const char* end;
		const ext::valve::KeyValuesOptions& options;
		bool whole = true; // false once something was not right

		// the next token: a string (quoted or not), a brace (unquoted: a quoted one is a string), a condition's text, or the end (the text's, or a NUL: a .phy's text is followed by whatever the file ends with)
		Token next( uf::stl::string& text ) {
			text.clear();
			while ( at < end && *at ) {
				if ( std::isspace( (unsigned char) *at ) ) { ++at; continue; }
				if ( at[0] == '/' && at + 1 < end && at[1] == '/' ) { while ( at < end && *at && *at != '\n' ) ++at; continue; }
				break;
			}
			if ( at >= end || !*at ) return Token::END;

			if ( *at == '{' ) { ++at; return Token::OPEN; }
			if ( *at == '}' ) { ++at; return Token::CLOSE; }
			if ( *at == '"' ) {
				++at;
				while ( at < end && *at && *at != '"' ) {
					if ( options.escapes && *at == '\\' && at + 1 < end ) {
						switch ( at[1] ) {
							case 'n': text += '\n'; at += 2; continue;
							case 't': text += '\t'; at += 2; continue;
							case '\\': text += '\\'; at += 2; continue;
							case '"': text += '"'; at += 2; continue;
							default: break; // (not one that is known: it is what it is)
						}
					}
					text += *at++;
				}
				if ( at < end && *at == '"' ) ++at;
				else whole = false; // never closed
				return Token::STRING;
			}
			if ( *at == '[' ) { // a condition, `[$NAME]` (and `[!$NAME && ...]`); any other thing in brackets, `[1 0 0]`, is a value as it is written
				const char* close = at + 1;
				while ( close < end && *close && *close != ']' && *close != '\n' ) ++close;
				if ( close < end && *close == ']' ) {
					const char* inner = at + 1;
					while ( inner < close && ( std::isspace( (unsigned char) *inner ) || *inner == '!' ) ) ++inner;
					bool condition = inner < close && *inner == '$';
					if ( condition ) text.assign( at + 1, close ); else text.assign( at, close + 1 );
					at = close + 1;
					return condition ? Token::CONDITION : Token::STRING;
				}
			}
			const char* start = at;
			while ( at < end && *at && !std::isspace( (unsigned char) *at ) && *at != '"' && *at != '{' && *at != '}' ) ++at;
			if ( at == start ) ++at; // (nothing that moves it on is not a thing that can be left)
			text.assign( start, at );
			return Token::STRING;
		}
	};

	// `$A`, `!$A`, `$A && $B`, `$A || $B` (`!` over `&&` over `||`): true for the names that are defined, and for nothing that is not understood
	struct Condition {
		const uf::stl::string& text;
		const ext::valve::KeyValuesOptions& options;
		size_t at = 0;

		void skip() { while ( at < text.size() && std::isspace( (unsigned char) text[at] ) ) ++at; }
		bool match( const char* what ) {
			skip();
			size_t length = std::strlen( what );
			if ( text.compare( at, length, what ) != 0 ) return false;
			at += length;
			return true;
		}
		bool unary() {
			skip();
			if ( match( "!" ) ) return !unary();
			if ( !match( "$" ) ) { ok = false; at = text.size(); return false; }
			size_t start = at;
			while ( at < text.size() && ( std::isalnum( (unsigned char) text[at] ) || text[at] == '_' ) ) ++at;
			uf::stl::string name = text.substr( start, at - start );
			for ( auto& define : options.defines ) if ( equalsAnyCase( define, name ) ) return true;
			return false;
		}
		bool both() { bool value = unary(); while ( match( "&&" ) ) value = unary() && value; return value; }
		bool either() { bool value = both(); while ( match( "||" ) ) value = both() || value; return value; }
		bool ok = true;
		bool evaluate() { bool value = either(); skip(); return ok && at >= text.size() && value; }
	};

	bool read( Reader& reader, ext::valve::KeyValues& into, size_t depth ) {
		using ext::valve::KeyValues;
		if ( depth > 64 ) { reader.whole = false; return false; }

		uf::stl::string text;
		while ( true ) {
			Token token = reader.next( text );
			if ( token == Token::END ) return depth == 0; // (a block that is not closed)
			if ( token == Token::CLOSE ) {
				if ( depth == 0 ) { reader.whole = false; continue; } // (a brace that closes nothing)
				return true;
			}
			if ( token == Token::CONDITION ) { reader.whole = false; continue; }

			KeyValues entry;
			bool accepted = true;
			Token value = token;
			if ( token == Token::STRING ) {
				entry.key = text;
				value = reader.next( text );
				if ( value == Token::CONDITION ) {
					accepted = Condition{ text, reader.options }.evaluate();
					value = reader.next( text );
				}
			} // (else a block with no key)

			if ( value == Token::OPEN ) {
				entry.block = true;
				bool closed = read( reader, entry, depth + 1 );
				if ( !closed ) { reader.whole = false; into.children.emplace_back( std::move( entry ) ); return false; }
			} else if ( value == Token::STRING ) {
				entry.value = text;
			} else { // a key with nothing after it: the end, or the brace that closes this block
				reader.whole = false;
				if ( value == Token::CLOSE ) { if ( depth == 0 ) continue; return true; }
				return false;
			}

			// (a condition after an entry is its too)
			Reader peek = reader;
			if ( peek.next( text ) == Token::CONDITION ) {
				accepted = Condition{ text, reader.options }.evaluate() && accepted;
				reader.at = peek.at;
			}
			if ( accepted ) into.children.emplace_back( std::move( entry ) );
		}
	}
}

const ext::valve::KeyValues* ext::valve::KeyValues::find( const uf::stl::string& name ) const {
	for ( auto& child : children ) if ( equalsAnyCase( child.key, name ) ) return &child;
	return NULL;
}

uf::stl::string ext::valve::KeyValues::get( const uf::stl::string& name, const uf::stl::string& fallback ) const {
	for ( auto it = children.rbegin(); it != children.rend(); ++it ) if ( !it->block && equalsAnyCase( it->key, name ) ) return it->value;
	return fallback;
}

bool ext::valve::parseKeyValues( ext::valve::KeyValues& root, const uf::stl::string& text, const ext::valve::KeyValuesOptions& options ) {
	root = ext::valve::KeyValues{};
	root.block = true;
	Reader reader{ text.data(), text.data() + text.size(), options };
	bool closed = read( reader, root, 0 );
	return closed && reader.whole;
}
#endif
