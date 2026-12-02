package godot

import (
	"runtime/metrics"
	"sync"
	_ "unsafe"
)

// What the engine has allocated is in Go's heap (core/os/memory.cpp), so what
// it says is in use is the heap's objects: those that are live, and those that
// the collector has not freed yet. The most is the most that was read.
var memory struct {
	sync.Mutex
	sample [1]metrics.Sample
	max    uint64
}

//go:linkname memoryUsage github.com/splizard/godot.c_gd_cc_memory_usage
func memoryUsage() uint64 {
	memory.Lock()
	defer memory.Unlock()
	memory.sample[0].Name = "/memory/classes/heap/objects:bytes"
	metrics.Read(memory.sample[:])
	used := memory.sample[0].Value.Uint64()
	memory.max = max(memory.max, used)
	return used
}

//go:linkname memoryMaxUsage github.com/splizard/godot.c_gd_cc_memory_max_usage
func memoryMaxUsage() uint64 {
	memoryUsage()
	memory.Lock()
	defer memory.Unlock()
	return memory.max
}
