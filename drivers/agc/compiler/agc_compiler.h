#ifndef AGC_COMPILER_H
#define AGC_COMPILER_H

// Compiles a shader's SPIR-V stages to the machine code of a PlayStation 5's GPU, in the process that asks: with
// Mesa's SPIR-V reader, its NIR passes, its RADV driver's, and its ACO compiler (thirdparty/mesa). No Vulkan driver
// nor device is needed, nothing is read from the environment or from files, and any number of threads may compile at
// once.

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
	AGC_COMPILER_STAGE_VERTEX,
	AGC_COMPILER_STAGE_FRAGMENT,
	AGC_COMPILER_STAGE_COMPUTE,
} AGCCompilerStage;

typedef struct {
	AGCCompilerStage stage;
	const uint32_t *spirv; // Its entry point is main.
	size_t spirv_word_count;
} AGCCompilerSource;

typedef struct {
	uint32_t set;
	uint32_t binding;
	uint32_t descriptor_type; // A VkDescriptorType.
	uint32_t descriptor_count;
	uint32_t stage_flags; // VkShaderStageFlags.
} AGCCompilerBinding;

// The stages are a vertex and a fragment one, a vertex one alone, or a compute one. Nothing of the pipeline's state is
// the compiled code's to know: what a vertex is made of is left to when it is drawn (the driver that draws puts its
// own fetch before the vertex program), and every colour is written as four floats.
typedef struct {
	const AGCCompilerSource *sources;
	uint32_t source_count;

	const AGCCompilerBinding *bindings;
	uint32_t binding_count;

	uint32_t push_constant_size; // In bytes, 0 without push constants.

	// How many colours are drawn to, at most 8.
	uint32_t color_count;

	// For a shader that draws to several layers at once, one view each, how many. 0 for any other.
	uint32_t view_count;

	// For a shader that has specialization constants, which nobody knows the values of before it is drawn with: the
	// code reads them when it runs, from a uniform buffer that is the only binding of this set, one that nothing of
	// `bindings` is of. The buffer has a word for each constant, the word of a constant being at four times its id.
	// -1 to compile the values that the constants have in the SPIR-V into the code.
	int32_t constants_set;

	// For an emulator of the console: nothing that Kyty does not run is compiled to.
	bool emulated_gpu;
} AGCCompilerRequest;

typedef struct {
	AGCCompilerStage stage;

	uint8_t *code;
	size_t code_size;

	// What the code expects of whoever runs it, and the values of the registers that go with it, as lines of
	// "key value...".
	char *facts;
} AGCCompiledStage;

typedef struct {
	// In the order they were compiled in, which is not that of the request: the fragment stage is before the vertex one.
	AGCCompiledStage stages[2];
	uint32_t stage_count;

	// The size of each set's table of descriptors, and for each binding where in the table its descriptors are, how
	// far apart, and, for a buffer with a dynamic offset, which is not in the table, its place among those of all the
	// sets:
	//
	//	set <set> size <bytes>
	//	binding <set> <binding> offset <bytes> type <VkDescriptorType> count <count> stride <bytes> dynamic <index or -1>
	char *layout;

	// What was wrong with the request. NULL when it was compiled.
	char *error;
} AGCCompilerResult;

// True when everything was compiled. What the result has, when it was and when it was not, is to be given back with
// agc_compiler_result_free.
bool agc_compiler_compile(const AGCCompilerRequest *p_request, AGCCompilerResult *r_result);

void agc_compiler_result_free(AGCCompilerResult *p_result);

#ifdef __cplusplus
}
#endif

#endif // AGC_COMPILER_H
