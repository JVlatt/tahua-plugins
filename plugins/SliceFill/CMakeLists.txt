tahua_add_plugin(SliceFill
    ID      TE08
    TYPE    effect
    VERSION 1.0
    DESCRIPTION "Ink or liquid that spreads from a point and fills the Advanced Output slices"
    SOURCES SliceFill.h SliceFill.cpp Flood.h Flood.cpp)
tahua_add_slices(SliceFill)
