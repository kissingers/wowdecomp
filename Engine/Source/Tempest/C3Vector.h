#ifndef ENGINE_SOURCE_TEMPEST_C3VECTOR_H
#define ENGINE_SOURCE_TEMPEST_C3VECTOR_H

#include <cstddef>
#include <cstdint>
#ifdef WOWDECOMP_ARCH_64
#include <cmath>
#endif

class C2Vector;
class C4Vector;
class CImVector;

class C3Vector {
    public:
    enum EAxis {
        AXIS_X = 0,
        AXIS_Y = 1,
        AXIS_Z = 2,
        C3AXIS_X = 0,
        C3AXIS_Y = 1,
        C3AXIS_Z = 2
    };

    static C3Vector Cross(const C3Vector& a, const C3Vector& b);
    static float Distance(const C3Vector& a, const C3Vector& b);
    static C3Vector Max(const C3Vector& a, const C3Vector& b);
    static C3Vector Min(const C3Vector& a, const C3Vector& b);

    /* 0000 */ float x;
    /* 0004 */ float y;
    /* 0008 */ float z;

    C3Vector();
    C3Vector(float x, float y, float z);
    C3Vector(const C4Vector& v);
    C3Vector(const CImVector& color);
    EAxis MajorAxis() const;
    EAxis MinorAxis() const;
    void Maximize(const C3Vector& v);
    void Minimize(const C3Vector& v);
    void Normalize();
    void NormalizeSafe();
    void FlushDenormals();
    float SquaredMag() const;
    void Zero();
    C3Vector operator-() const;
    C3Vector& operator+=(const C3Vector& v);
    C3Vector& operator-=(const C3Vector& v);
    C3Vector& operator*=(float s);
    C3Vector& operator/=(float s);
};

C3Vector operator+(const C3Vector& l, const C3Vector& r);
C3Vector operator-(const C3Vector& l, const C3Vector& r);
C3Vector operator*(const C3Vector& l, float r);
bool operator==(const C3Vector& l, const C3Vector& r);
bool operator!=(const C3Vector& l, const C3Vector& r);
C3Vector operator%(const C3Vector& l, const C2Vector& r);

// INLINED
inline C3Vector::C3Vector() {
    this->x = 0.0f;
    this->y = 0.0f;
    this->z = 0.0f;
}

// INLINED
inline C3Vector::C3Vector(float x, float y, float z) {
    this->x = x;
    this->y = y;
    this->z = z;
}

#ifdef WOWDECOMP_ARCH_64
inline void C3Vector::Zero() {
    this->x = 0.0f;
    this->y = 0.0f;
    this->z = 0.0f;
}

inline float C3Vector::SquaredMag() const {
    return this->x * this->x + this->y * this->y + this->z * this->z;
}

inline C3Vector C3Vector::operator-() const {
    return C3Vector(-this->x, -this->y, -this->z);
}

inline C3Vector& C3Vector::operator+=(const C3Vector& v) {
    this->x += v.x;
    this->y += v.y;
    this->z += v.z;
    return *this;
}

inline C3Vector& C3Vector::operator-=(const C3Vector& v) {
    this->x -= v.x;
    this->y -= v.y;
    this->z -= v.z;
    return *this;
}

inline C3Vector& C3Vector::operator*=(float s) {
    this->x *= s;
    this->y *= s;
    this->z *= s;
    return *this;
}

inline C3Vector& C3Vector::operator/=(float s) {
    float scale = 1.0f / s;
    this->x *= scale;
    this->y *= scale;
    this->z *= scale;
    return *this;
}

inline void C3Vector::Normalize() {
    float scale = 1.0f / sqrtf(this->z * this->z + this->y * this->y + this->x * this->x);
    this->x *= scale;
    this->y *= scale;
    this->z *= scale;
}

inline void C3Vector::NormalizeSafe() {
    float length = this->z * this->z + this->y * this->y + this->x * this->x;
    if (length > 0.00000023841858f) {
        float scale = 1.0f / sqrtf(length);
        this->x *= scale;
        this->y *= scale;
        this->z *= scale;
    }
}

inline C3Vector C3Vector::Cross(const C3Vector& a, const C3Vector& b) {
    return C3Vector(
        b.z * a.y - a.z * b.y,
        a.z * b.x - b.z * a.x,
        b.y * a.x - b.x * a.y
    );
}

inline float C3Vector::Distance(const C3Vector& a, const C3Vector& b) {
    float dx = a.x - b.x;
    float dy = a.y - b.y;
    float dz = a.z - b.z;
    return sqrtf(dx * dx + dy * dy + dz * dz);
}

inline C3Vector C3Vector::Min(const C3Vector& a, const C3Vector& b) {
    return C3Vector(b.x <= a.x ? b.x : a.x, b.y <= a.y ? b.y : a.y, b.z <= a.z ? b.z : a.z);
}

inline C3Vector C3Vector::Max(const C3Vector& a, const C3Vector& b) {
    return C3Vector(b.x >= a.x ? b.x : a.x, b.y >= a.y ? b.y : a.y, b.z >= a.z ? b.z : a.z);
}

inline C3Vector operator+(const C3Vector& l, const C3Vector& r) {
    return C3Vector(l.x + r.x, l.y + r.y, l.z + r.z);
}

inline C3Vector operator-(const C3Vector& l, const C3Vector& r) {
    return C3Vector(l.x - r.x, l.y - r.y, l.z - r.z);
}

inline C3Vector operator*(const C3Vector& l, float r) {
    return C3Vector(l.x * r, l.y * r, l.z * r);
}

inline bool operator==(const C3Vector& l, const C3Vector& r) {
    return r.x == l.x && r.y == l.y && r.z == l.z;
}

inline bool operator!=(const C3Vector& l, const C3Vector& r) {
    return r.x != l.x || r.y != l.y || r.z != l.z;
}
#endif

#endif
