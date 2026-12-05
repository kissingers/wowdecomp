#ifndef ENGINE_SOURCE_TEMPEST_C44MATRIX_H
#define ENGINE_SOURCE_TEMPEST_C44MATRIX_H

#include <cstddef>
#include <cstdint>
#ifdef WOWDECOMP_ARCH_64
#include <emmintrin.h>
#include <xmmintrin.h>
#endif
#include "Engine/Source/Tempest/C3Vector.h"
#include "Engine/Source/Tempest/C4Vector.h"

class C33Matrix;
class C34Matrix;
class C4Quaternion;

class C44Matrix {
    public:
    static void FromQuaternion(const C4Quaternion& q, C44Matrix& m);
    static C44Matrix Rotation(float angle, const C3Vector& axis, bool normalized);
    static C44Matrix RotationAroundX(float angle);
    static C44Matrix RotationAroundY(float angle);
    static C44Matrix RotationAroundZ(float angle);

    /* 0000 */ float a0;
    /* 0004 */ float a1;
    /* 0008 */ float a2;
    /* 000C */ float a3;
    /* 0010 */ float b0;
    /* 0014 */ float b1;
    /* 0018 */ float b2;
    /* 001C */ float b3;
    /* 0020 */ float c0;
    /* 0024 */ float c1;
    /* 0028 */ float c2;
    /* 002C */ float c3;
    /* 0030 */ float d0;
    /* 0034 */ float d1;
    /* 0038 */ float d2;
    /* 003C */ float d3;

    C44Matrix();
    explicit C44Matrix(float scale);
    C44Matrix(float a0, float a1, float a2, float a3, float b0, float b1, float b2, float b3, float c0, float c1, float c2, float c3, float d0, float d1, float d2, float d3);
    C44Matrix(const C33Matrix& m);
    C44Matrix(const C34Matrix& m);
    C44Matrix(const C3Vector& x, const C3Vector& y, const C3Vector& z, const C3Vector& w);
    C44Matrix(const C4Quaternion& q);
    C44Matrix Adjoint() const;
    C44Matrix AffineInverse() const;
    C44Matrix AffineInverse(float scale) const;
    float Determinant() const;
    void Identity();
    C44Matrix Inverse() const;
    C44Matrix Inverse(float determinant) const;
    void Rotate(const C4Quaternion& q);
    void RotateAroundX(float angle);
    void RotateAroundY(float angle);
    void RotateAroundZ(float angle);
    void Scale(const C3Vector& scale);
    void Scale(float scale);
    void Translate(const C3Vector& move);
    C44Matrix Transpose() const;
    C44Matrix& operator*=(const C44Matrix& m);
    C44Matrix& operator*=(float s);
    C44Matrix& operator=(const C44Matrix& m);
    C44Matrix& operator=(const C4Quaternion& q);
};

bool operator!=(const C44Matrix& l, const C44Matrix& r);
bool operator==(const C44Matrix& l, const C44Matrix& r);
C44Matrix operator*(const C44Matrix& l, const C44Matrix& r);
C44Matrix operator*(const C44Matrix& l, float s);
C3Vector operator*(const C3Vector& v, const C44Matrix& m);
C3Vector operator*(const C44Matrix& m, const C3Vector& v);
C4Vector operator*(const C4Vector& v, const C44Matrix& m);
C3Vector operator*=(C3Vector& v, const C44Matrix& m);
C44Matrix operator+(const C44Matrix& l, const C44Matrix& r);
C3Vector TransformDirection(const C3Vector& v, const C44Matrix& m);

#ifdef WOWDECOMP_ARCH_64
inline C44Matrix::C44Matrix() {
    _mm_storeu_ps(&this->a0, _mm_set_ps(0.0f, 0.0f, 0.0f, 1.0f));
    _mm_storeu_ps(&this->b0, _mm_set_ps(0.0f, 0.0f, 1.0f, 0.0f));
    _mm_storeu_ps(&this->c0, _mm_set_ps(0.0f, 1.0f, 0.0f, 0.0f));
    _mm_storeu_ps(&this->d0, _mm_set_ps(1.0f, 0.0f, 0.0f, 0.0f));
}

inline void C44Matrix::Identity() {
    _mm_storeu_ps(&this->a0, _mm_set_ps(0.0f, 0.0f, 0.0f, 1.0f));
    _mm_storeu_ps(&this->b0, _mm_set_ps(0.0f, 0.0f, 1.0f, 0.0f));
    _mm_storeu_ps(&this->c0, _mm_set_ps(0.0f, 1.0f, 0.0f, 0.0f));
    _mm_storeu_ps(&this->d0, _mm_set_ps(1.0f, 0.0f, 0.0f, 0.0f));
}

inline C44Matrix& C44Matrix::operator=(const C44Matrix& m) {
    _mm_storeu_ps(&this->a0, _mm_loadu_ps(&m.a0));
    _mm_storeu_ps(&this->b0, _mm_loadu_ps(&m.b0));
    _mm_storeu_ps(&this->c0, _mm_loadu_ps(&m.c0));
    _mm_storeu_ps(&this->d0, _mm_loadu_ps(&m.d0));
    return *this;
}

inline void C44Matrix::Translate(const C3Vector& move) {
    this->d0 += this->a0 * move.x + this->b0 * move.y + this->c0 * move.z;
    this->d1 += this->a1 * move.x + this->b1 * move.y + this->c1 * move.z;
    this->d2 += this->a2 * move.x + this->b2 * move.y + this->c2 * move.z;
}

inline void C44Matrix::Scale(const C3Vector& scale) {
    this->a0 *= scale.x;
    this->a1 *= scale.x;
    this->a2 *= scale.x;
    this->b0 *= scale.y;
    this->b1 *= scale.y;
    this->b2 *= scale.y;
    this->c0 *= scale.z;
    this->c1 *= scale.z;
    this->c2 *= scale.z;
}

inline void C44Matrix::Scale(float scale) {
    this->a0 *= scale;
    this->a1 *= scale;
    this->a2 *= scale;
    this->b0 *= scale;
    this->b1 *= scale;
    this->b2 *= scale;
    this->c0 *= scale;
    this->c1 *= scale;
    this->c2 *= scale;
}

inline C44Matrix C44Matrix::Transpose() const {
    __m128 r0 = _mm_loadu_ps(&this->a0);
    __m128 r1 = _mm_loadu_ps(&this->b0);
    __m128 r2 = _mm_loadu_ps(&this->c0);
    __m128 r3 = _mm_loadu_ps(&this->d0);
    _MM_TRANSPOSE4_PS(r0, r1, r2, r3);
    C44Matrix result;
    _mm_storeu_ps(&result.a0, r0);
    _mm_storeu_ps(&result.b0, r1);
    _mm_storeu_ps(&result.c0, r2);
    _mm_storeu_ps(&result.d0, r3);
    return result;
}

inline C44Matrix operator+(const C44Matrix& l, const C44Matrix& r) {
    C44Matrix result;
    _mm_storeu_ps(&result.a0, _mm_add_ps(_mm_loadu_ps(&l.a0), _mm_loadu_ps(&r.a0)));
    _mm_storeu_ps(&result.b0, _mm_add_ps(_mm_loadu_ps(&l.b0), _mm_loadu_ps(&r.b0)));
    _mm_storeu_ps(&result.c0, _mm_add_ps(_mm_loadu_ps(&l.c0), _mm_loadu_ps(&r.c0)));
    _mm_storeu_ps(&result.d0, _mm_add_ps(_mm_loadu_ps(&l.d0), _mm_loadu_ps(&r.d0)));
    return result;
}

inline C44Matrix operator*(const C44Matrix& l, const C44Matrix& r) {
    const __m128 rb0 = _mm_loadu_ps(&r.a0);
    const __m128 rb1 = _mm_loadu_ps(&r.b0);
    const __m128 rb2 = _mm_loadu_ps(&r.c0);
    const __m128 rb3 = _mm_loadu_ps(&r.d0);

    auto mulRow = [rb0, rb1, rb2, rb3](const float* row) -> __m128 {
        __m128 v = _mm_loadu_ps(row);
        __m128 res = _mm_mul_ps(_mm_shuffle_ps(v, v, _MM_SHUFFLE(0, 0, 0, 0)), rb0);
        res = _mm_add_ps(res, _mm_mul_ps(_mm_shuffle_ps(v, v, _MM_SHUFFLE(1, 1, 1, 1)), rb1));
        res = _mm_add_ps(res, _mm_mul_ps(_mm_shuffle_ps(v, v, _MM_SHUFFLE(2, 2, 2, 2)), rb2));
        res = _mm_add_ps(res, _mm_mul_ps(_mm_shuffle_ps(v, v, _MM_SHUFFLE(3, 3, 3, 3)), rb3));
        return res;
    };

    C44Matrix result;
    _mm_storeu_ps(&result.a0, mulRow(&l.a0));
    _mm_storeu_ps(&result.b0, mulRow(&l.b0));
    _mm_storeu_ps(&result.c0, mulRow(&l.c0));
    _mm_storeu_ps(&result.d0, mulRow(&l.d0));
    return result;
}

inline C44Matrix operator*(const C44Matrix& l, float s) {
    const __m128 sv = _mm_set1_ps(s);
    C44Matrix result;
    _mm_storeu_ps(&result.a0, _mm_mul_ps(_mm_loadu_ps(&l.a0), sv));
    _mm_storeu_ps(&result.b0, _mm_mul_ps(_mm_loadu_ps(&l.b0), sv));
    _mm_storeu_ps(&result.c0, _mm_mul_ps(_mm_loadu_ps(&l.c0), sv));
    _mm_storeu_ps(&result.d0, _mm_mul_ps(_mm_loadu_ps(&l.d0), sv));
    return result;
}

inline C44Matrix& C44Matrix::operator*=(const C44Matrix& m) {
    *this = *this * m;
    return *this;
}

inline C44Matrix& C44Matrix::operator*=(float s) {
    *this = *this * s;
    return *this;
}

inline C3Vector operator*(const C3Vector& v, const C44Matrix& m) {
    __m128 r = _mm_mul_ps(_mm_set1_ps(v.x), _mm_loadu_ps(&m.a0));
    r = _mm_add_ps(r, _mm_mul_ps(_mm_set1_ps(v.y), _mm_loadu_ps(&m.b0)));
    r = _mm_add_ps(r, _mm_mul_ps(_mm_set1_ps(v.z), _mm_loadu_ps(&m.c0)));
    r = _mm_add_ps(r, _mm_loadu_ps(&m.d0));
    alignas(16) float tmp[4];
    _mm_store_ps(tmp, r);
    return C3Vector(tmp[0], tmp[1], tmp[2]);
}

inline C4Vector operator*(const C4Vector& v, const C44Matrix& m) {
    __m128 vv = _mm_loadu_ps(&v.x);
    __m128 r = _mm_mul_ps(_mm_shuffle_ps(vv, vv, _MM_SHUFFLE(0, 0, 0, 0)), _mm_loadu_ps(&m.a0));
    r = _mm_add_ps(r, _mm_mul_ps(_mm_shuffle_ps(vv, vv, _MM_SHUFFLE(1, 1, 1, 1)), _mm_loadu_ps(&m.b0)));
    r = _mm_add_ps(r, _mm_mul_ps(_mm_shuffle_ps(vv, vv, _MM_SHUFFLE(2, 2, 2, 2)), _mm_loadu_ps(&m.c0)));
    r = _mm_add_ps(r, _mm_mul_ps(_mm_shuffle_ps(vv, vv, _MM_SHUFFLE(3, 3, 3, 3)), _mm_loadu_ps(&m.d0)));
    C4Vector result;
    _mm_storeu_ps(&result.x, r);
    return result;
}

inline C3Vector operator*=(C3Vector& v, const C44Matrix& m) {
    v = v * m;
    return v;
}

inline C3Vector TransformDirection(const C3Vector& v, const C44Matrix& m) {
    __m128 r = _mm_mul_ps(_mm_set1_ps(v.x), _mm_loadu_ps(&m.a0));
    r = _mm_add_ps(r, _mm_mul_ps(_mm_set1_ps(v.y), _mm_loadu_ps(&m.b0)));
    r = _mm_add_ps(r, _mm_mul_ps(_mm_set1_ps(v.z), _mm_loadu_ps(&m.c0)));
    alignas(16) float tmp[4];
    _mm_store_ps(tmp, r);
    return C3Vector(tmp[0], tmp[1], tmp[2]);
}
#endif

#endif
