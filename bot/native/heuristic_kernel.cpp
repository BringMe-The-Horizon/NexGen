// Optional exact two-coordinate norm; original Python hypot is the fallback.
// Every entry point is called with the GIL held (ctypes.PyDLL/PYFUNCTYPE).
#include <Python.h>
#include <cmath>
#include <cfloat>
#include <algorithm>
#include <new>
#include <cstdint>
#define API extern "C" __declspec(dllexport)

struct Context {
    Context* previous;
    PyObject* hypot;
    const double* xy;
    int count;
    int native_norm;
    double gx, gy, stop;
    PyObject *error_type=nullptr, *error_value=nullptr, *error_trace=nullptr;
};
static thread_local Context* current=nullptr;

API std::uint32_t bridge_abi_version() {return 1;}

API void* bridge_begin(PyObject* hypot,const double* xy,int count,double gx,double gy,double stop,int native_norm) {
    if(!PyGILState_Check() || !PyCallable_Check(hypot) || !xy || count<1 ||
       !std::isfinite(gx) || !std::isfinite(gy) || !std::isfinite(stop)) {
        PyErr_SetString(PyExc_ValueError,"Invalid heuristic context");return nullptr;
    }
    Context* ctx=new(std::nothrow) Context{current,hypot,xy,count,native_norm,gx,gy,stop};
    if(!ctx) {PyErr_NoMemory();return nullptr;}
    Py_INCREF(hypot);current=ctx;return ctx;
}

static double capture_error(Context* ctx) {
    PyErr_Fetch(&ctx->error_type,&ctx->error_value,&ctx->error_trace);
    return 0.0;
}


// Two-coordinate specialization of CPython 3.12.8 vector_norm/dl_fast_sum/dl_mul.
// Copyright (c) 2001-2023 Python Software Foundation; All Rights Reserved.
// PSF License v2: see CPython-heuristic-LICENSE.txt. Changes: finite normal two-coordinate
// specialization; original Python callable remains the exceptional fallback.
// Source: https://github.com/python/cpython/blob/v3.12.8/Modules/mathmodule.c
static bool python_norm_two(double x,double y,double& result) {
    double v[2]={std::abs(x),std::abs(y)};
    const double largest=std::max(v[0],v[1]);
    if(!std::isfinite(v[0]) || !std::isfinite(v[1]))return false;
    if(largest==0.0) {result=0.0;return true;}
    if(largest<DBL_MIN)return false;
    int exponent;std::frexp(largest,&exponent);
    const double scale=std::ldexp(1.0,-exponent);
    double total=1.0,square_error=0.0,sum_error=0.0;
    for(double value:v) {
        value*=scale;
        const double product=value*value;
        const double product_error=std::fma(value,value,-product);
        const double added=total+product;
        const double added_error=(total-added)+product;
        total=added;square_error+=product_error;sum_error+=added_error;
    }
    double root=std::sqrt(total-1.0+(square_error+sum_error));
    const double product=-root*root;
    const double product_error=std::fma(-root,root,-product);
    const double added=total+product;
    const double added_error=(total-added)+product;
    total=added;square_error+=product_error;sum_error+=added_error;
    const double residual=total-1.0+(square_error+sum_error);
    root+=residual/(2.0*root);
    result=root/scale;return true;
}

API double bridge_remaining(int node) {
    Context* ctx=current;
    if(!ctx) {PyErr_SetString(PyExc_RuntimeError,"Missing heuristic context");return 0.0;}
    if(ctx->error_type)return 0.0;
    if(node<0 || node>=ctx->count) {
        PyErr_SetString(PyExc_IndexError,"Heuristic node out of range");return capture_error(ctx);
    }
    if(ctx->native_norm) {
        double distance;
        if(python_norm_two(ctx->xy[2*node]-ctx->gx,ctx->xy[2*node+1]-ctx->gy,distance)) {
            const double value=distance/256.0-ctx->stop;
            return value>0.0?value:0.0;
        }
    }
    // Eligible graph/goal coordinates have exact finite double differences.
    PyObject* args[2]={PyFloat_FromDouble(ctx->xy[2*node]-ctx->gx),nullptr};
    if(!args[0])return capture_error(ctx);
    args[1]=PyFloat_FromDouble(ctx->xy[2*node+1]-ctx->gy);
    if(!args[1]) {Py_DECREF(args[0]);return capture_error(ctx);}
    PyObject* result=PyObject_Vectorcall(ctx->hypot,args,2,nullptr);
    Py_DECREF(args[0]);Py_DECREF(args[1]);
    if(!result)return capture_error(ctx);
    double distance=PyFloat_AsDouble(result);Py_DECREF(result);
    if(PyErr_Occurred())return capture_error(ctx);
    const double value=distance/256.0-ctx->stop;
    return value>0.0?value:0.0;
}

API int bridge_end(void* token) {
    Context* ctx=static_cast<Context*>(token);
    if(!ctx || current!=ctx) {
        PyErr_SetString(PyExc_RuntimeError,"Heuristic context stack mismatch");return 0;
    }
    current=ctx->previous;
    Py_DECREF(ctx->hypot);
    PyObject *type=ctx->error_type,*value=ctx->error_value,*trace=ctx->error_trace;
    delete ctx;
    if(type) {PyErr_Restore(type,value,trace);return 0;}
    return 1;
}

API int bridge_depth() {
    int depth=0;for(auto ctx=current;ctx;ctx=ctx->previous)++depth;return depth;
}

API void bridge_values(const int* nodes,int count,double* output) {
    for(int i=0;i<count;++i)output[i]=bridge_remaining(nodes[i]);
}
