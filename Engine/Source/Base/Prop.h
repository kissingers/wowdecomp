#ifndef ENGINE_SOURCE_BASE_PROP_H
#define ENGINE_SOURCE_BASE_PROP_H

#include "Engine/Source/Base/Types.h"

HPROPCONTEXT PropCreateContext();
void PropDeleteContext(HPROPCONTEXT context);
void PropDestroy();
void PropInitialize();

#if defined(WOWDECOMP_ARCH_64)
namespace BasePropDetail {
    extern thread_local HPROPCONTEXT tl_propContext;
}

inline void PropSelectContext(HPROPCONTEXT context) {
    BasePropDetail::tl_propContext = context;
}

inline HPROPCONTEXT PropGetSelectedContext() {
    return BasePropDetail::tl_propContext;
}

inline void* PropGet(PROPERTY id) {
    void** context = reinterpret_cast<void**>(BasePropDetail::tl_propContext);
    return context ? context[id] : nullptr;
}

inline void PropSet(PROPERTY id, void* value) {
    void** context = reinterpret_cast<void**>(BasePropDetail::tl_propContext);
    if (context) {
        context[id] = value;
    }
}
#else
void* PropGet(PROPERTY id);
HPROPCONTEXT PropGetSelectedContext();
void PropSelectContext(HPROPCONTEXT context);
void PropSet(PROPERTY id, void* value);
#endif

#endif
