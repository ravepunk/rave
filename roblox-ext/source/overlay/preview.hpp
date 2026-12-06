#ifndef preview_hpp
#define preview_hpp

#include <features/visuals.hpp>

// A character-only preview, automatically fitted to its movable window.
// ESP elements follow the settings in the Visual tab.
struct preview_t
{
    bool enabled = false;
    void render( const visuals_t& style );
};

inline preview_t preview{};

#endif // preview_hpp
