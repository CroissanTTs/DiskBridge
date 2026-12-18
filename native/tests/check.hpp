#pragma once
#include <iostream>
#include <cstdlib>
#define CHECK(b) do { if (!(b)) { std::cerr << __FILE__ << "#" << __LINE__ << " failed " << #b << std::endl; std::abort(); } } while(false)
#define REJECT(code, ...) do { bool refused=false; try { __VA_ARGS__; } catch(const db::Fault& f) { CHECK(f.number==(code)); refused=true; } CHECK(refused); }while(false)

