/*
 * PROJECT:     ReactOS SH-4 (Sega Dreamcast) port
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Run-time type information of the C++ modules built with RTTI
 * COPYRIGHT:   Copyright 2026 ReactOS SH-4 port contributors
 */

/*
 * A module built with -frtti (upstream: set_target_cpp_properties WITH_RTTI,
 * devmgr) has GCC emit a type_info object for each polymorphic class. The
 * object points into the virtual table of one of the three class kinds of
 * the Itanium C++ ABI (2.9.5), which libsupc++ defines; dynamic_cast calls
 * __dynamic_cast. The libsupc++ of the SH-4 toolchain is built for newlib
 * (see cpprt_sh4.cpp), so this file defines them: the three kinds, with the
 * data layout the compiler emits, and a __dynamic_cast that looks for the
 * target class among the public bases of the complete object. It is built
 * without RTTI itself, and only the modules that need it link it (target
 * sh4_um_rtti). Type names are compared too, as libsupc++ does when
 * __GXX_MERGED_TYPEINFO_NAMES is 0: a class used by two modules has a
 * type_info object in each of them.
 */

#include <stddef.h>
#include <windef.h>
#include <winbase.h>

extern "C" int __cdecl strcmp(const char *String1, const char *String2);

namespace std
{
    class type_info
    {
    public:
        virtual ~type_info();
        const char *__type_name;
    };

    type_info::~type_info()
    {
    }
}

namespace __cxxabiv1
{
    enum __rtti_kind
    {
        __kind_class,           /* no base class */
        __kind_si_class,        /* one public, non-virtual base at offset 0 */
        __kind_vmi_class        /* any other bases */
    };

    class __class_type_info : public std::type_info
    {
    public:
        virtual ~__class_type_info();
        virtual __rtti_kind __kind() const;
    };

    class __si_class_type_info : public __class_type_info
    {
    public:
        virtual ~__si_class_type_info();
        virtual __rtti_kind __kind() const;
        const __class_type_info *__base_type;
    };

    struct __base_class_type_info
    {
        const __class_type_info *__base_type;
        long __offset_flags;
    };

    enum
    {
        __virtual_mask = 0x1,
        __public_mask = 0x2,
        __offset_shift = 8
    };

    class __vmi_class_type_info : public __class_type_info
    {
    public:
        virtual ~__vmi_class_type_info();
        virtual __rtti_kind __kind() const;
        unsigned int __flags;
        unsigned int __base_count;
        __base_class_type_info __base_info[1];
    };

    __class_type_info::~__class_type_info()
    {
    }

    __rtti_kind __class_type_info::__kind() const
    {
        return __kind_class;
    }

    __si_class_type_info::~__si_class_type_info()
    {
    }

    __rtti_kind __si_class_type_info::__kind() const
    {
        return __kind_si_class;
    }

    __vmi_class_type_info::~__vmi_class_type_info()
    {
    }

    __rtti_kind __vmi_class_type_info::__kind() const
    {
        return __kind_vmi_class;
    }
}

using namespace __cxxabiv1;

static
bool
Sh4SameType(const std::type_info *Type1, const std::type_info *Type2)
{
    const char *Name1, *Name2;

    if (Type1 == Type2)
        return true;
    Name1 = Type1->__type_name;
    Name2 = Type2->__type_name;
    /* A leading '*' marks a name local to its module (anonymous namespace) */
    if (Name1[0] == '*' || Name2[0] == '*')
        return false;
    return (strcmp(Name1, Name2) == 0);
}

/* The subobjects of class Target in the object Object of class Type,
   through public bases: Found is the first one, Count the number of
   distinct ones */
static
void
Sh4FindSubobject(const __class_type_info *Type, const char *Object,
                 const __class_type_info *Target, const char **Found, unsigned int *Count)
{
    if (Sh4SameType(Type, Target))
    {
        if (*Count == 0)
        {
            *Found = Object;
            *Count = 1;
        }
        else if (*Found != Object)
        {
            (*Count)++;
        }
        return;
    }

    switch (Type->__kind())
    {
        case __kind_si_class:
            Sh4FindSubobject(static_cast<const __si_class_type_info *>(Type)->__base_type,
                             Object, Target, Found, Count);
            break;

        case __kind_vmi_class:
        {
            const __vmi_class_type_info *Vmi = static_cast<const __vmi_class_type_info *>(Type);
            unsigned int Index;

            for (Index = 0; Index < Vmi->__base_count; Index++)
            {
                long Flags = Vmi->__base_info[Index].__offset_flags;
                ptrdiff_t Offset = Flags >> __offset_shift;

                if (!(Flags & __public_mask))
                    continue;
                if (Flags & __virtual_mask)
                {
                    /* The offset of a virtual base is in the virtual table,
                       at the (negative) offset the flags give */
                    const char *VirtualTable = *reinterpret_cast<const char *const *>(Object);
                    Offset = *reinterpret_cast<const ptrdiff_t *>(VirtualTable + Offset);
                }
                Sh4FindSubobject(Vmi->__base_info[Index].__base_type, Object + Offset,
                                 Target, Found, Count);
            }
            break;
        }

        default:
            break;
    }
}

/*
 * dynamic_cast<Target *>(Source): Source points to a subobject of class
 * SourceType. The virtual table gives the complete object (offset to top,
 * at -2) and its class (at -1). The hint SourceToTarget is not used: the
 * whole hierarchy is searched, and an ambiguous target gives NULL.
 */
extern "C"
void *
__dynamic_cast(const void *Source, const __class_type_info *SourceType,
               const __class_type_info *Target, ptrdiff_t SourceToTarget)
{
    const ptrdiff_t *VirtualTable;
    const __class_type_info *WholeType;
    const char *Whole, *Found = NULL;
    unsigned int Count = 0;

    (void)SourceType;
    (void)SourceToTarget;

    if (!Source)
        return NULL;
    VirtualTable = *reinterpret_cast<const ptrdiff_t *const *>(Source);
    Whole = static_cast<const char *>(Source) + VirtualTable[-2];
    WholeType = reinterpret_cast<const __class_type_info *const *>(VirtualTable)[-1];
    if (!WholeType)
        return NULL;

    Sh4FindSubobject(WholeType, Whole, Target, &Found, &Count);
    return (Count == 1) ? const_cast<char *>(Found) : NULL;
}

/* dynamic_cast to a reference that fails, typeid of a null pointer: the
   modules are built without exceptions, so an SEH exception stands in for
   std::bad_cast and std::bad_typeid */
#define SH4_STATUS_BAD_CAST     0xE0000BC0UL
#define SH4_STATUS_BAD_TYPEID   0xE0000BC1UL

extern "C"
void
__cxa_bad_cast()
{
    RaiseException(SH4_STATUS_BAD_CAST, EXCEPTION_NONCONTINUABLE, 0, NULL);
    for (;;);
}

extern "C"
void
__cxa_bad_typeid()
{
    RaiseException(SH4_STATUS_BAD_TYPEID, EXCEPTION_NONCONTINUABLE, 0, NULL);
    for (;;);
}
