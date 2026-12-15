// agcsc compiles a shader's SPIR-V stages to the machine code of a PlayStation 5's GPU with Mesa's RADV driver and its
// ACO compiler, on a device that is not there (RADV_FORCE_FAMILY=navi21): it makes a Vulkan pipeline of them and the
// driver, which has been taught to (RADV_DUMP_CODE_DIR), writes each stage's code and what it expects in which register.
//
//	agcsc <request file> <output directory>
//
// A request is lines of:
//
//	stage <vertex|fragment|compute> <file.spv>
//	bind <set> <binding> <VkDescriptorType> <count> <VkShaderStageFlags>
//	push <bytes> <VkShaderStageFlags>
//	colors <count>
//	views <count>
//	constants <set>
//
// (views is for a shader that draws to several layers at once, one view each. constants is for a shader that has
// specialization constants, which nobody knows the values of before it is drawn with: the code reads them when it
// runs, from a uniform buffer that is the only binding of the given set, one that no bind line is of. The buffer has
// a word for each constant, the word of a constant being at four times its id.)
//
// Beside the driver's files (<n>_<VS|FS|CS>.bin, the code, and <n>_<VS|FS|CS>.txt, what the code expects) the output
// directory gets layout.txt: the size of each set's table of descriptors, and for each binding where in the table its
// descriptors are, how far apart, and, for a buffer with a dynamic offset, which is not in the table, its place among
// those of all the sets:
//
//	set <set> size <bytes>
//	binding <set> <binding> offset <bytes> type <VkDescriptorType> count <count> stride <bytes> dynamic <index or -1>
//
// It leaves with 0 when everything was compiled, and says on the standard error what was not.
//
// Nothing of the pipeline's state is the compiled code's to know: what a vertex is made of is left to when it is drawn
// (the driver that draws puts its own fetch before the vertex program), and every colour is written as four floats.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <vulkan/vulkan.h>

#define MAX_SETS 16
#define MAX_BINDINGS 256

static uint32_t *load(const char *path, size_t *size) {
	FILE *f = fopen(path, "rb");
	if (!f) {
		fprintf(stderr, "agcsc: cannot read %s\n", path);
		exit(1);
	}
	fseek(f, 0, SEEK_END);
	*size = ftell(f);
	fseek(f, 0, SEEK_SET);
	uint32_t *words = malloc(*size);
	if (fread(words, 1, *size, f) != *size) {
		exit(1);
	}
	fclose(f);
	return words;
}

static void check(VkResult result, const char *what) {
	if (result != VK_SUCCESS) {
		fprintf(stderr, "agcsc: %s: %d\n", what, result);
		exit(1);
	}
}

int main(int argc, char **argv) {
	if (argc < 3) {
		fprintf(stderr, "usage: agcsc <request file> <output directory>\n");
		return 2;
	}
	// The driver that compiles is the one AGCSC_ICD names (the .json file of the patched build), whatever other
	// drivers the machine has for its own GPU; without it, the one that the Vulkan loader is told of or finds.
	if (getenv("AGCSC_ICD")) {
		setenv("VK_DRIVER_FILES", getenv("AGCSC_ICD"), 1);
		setenv("VK_ICD_FILENAMES", getenv("AGCSC_ICD"), 1);
	}
	setenv("RADV_DUMP_CODE_DIR", argv[2], 1);
	// (The high half of every address that the code is given the low half of.)
	setenv("RADV_ADDRESS32_HI", "2", 0);
	setenv("RADV_FORCE_FAMILY", "navi21", 0);
	setenv("RADV_NULL_ADDRLIB", "1", 0);
	setenv("RADV_DEBUG", "nocache,nonggc", 0);
	setenv("MESA_SHADER_CACHE_DISABLE", "1", 0);

	VkPipelineShaderStageCreateInfo stages[3] = { 0 };
	struct {
		const char *path;
		VkShaderStageFlagBits stage;
	} sources[3];
	int stage_count = 0, compute = 0, colors = 1, views = 0, line_number = 0;
	static VkDescriptorSetLayoutBinding bindings[MAX_SETS][MAX_BINDINGS];
	uint32_t binding_count[MAX_SETS] = { 0 }, set_count = 0;
	VkPushConstantRange push = { 0 };

	FILE *request = fopen(argv[1], "r");
	if (!request) {
		fprintf(stderr, "agcsc: cannot read %s\n", argv[1]);
		return 1;
	}
	char line[4096];
	while (fgets(line, sizeof line, request)) {
		char kind[32], path[4000];
		unsigned a, b, c, d, e;
		line_number++;
		if (sscanf(line, "stage %31s %3999s", kind, path) == 2) {
			if (stage_count == 3) {
				fprintf(stderr, "agcsc: line %d: more than three stages\n", line_number);
				return 1;
			}
			sources[stage_count].path = strdup(path);
			if (!strcmp(kind, "vertex")) {
				sources[stage_count].stage = VK_SHADER_STAGE_VERTEX_BIT;
			} else if (!strcmp(kind, "fragment")) {
				sources[stage_count].stage = VK_SHADER_STAGE_FRAGMENT_BIT;
			} else if (!strcmp(kind, "compute")) {
				sources[stage_count].stage = VK_SHADER_STAGE_COMPUTE_BIT;
				compute = 1;
			} else {
				fprintf(stderr, "agcsc: line %d: a %s stage is not one that is compiled\n", line_number, kind);
				return 1;
			}
			stage_count++;
		} else if (sscanf(line, "bind %u %u %u %u %u", &a, &b, &c, &d, &e) == 5) {
			if (a >= MAX_SETS || binding_count[a] >= MAX_BINDINGS) {
				fprintf(stderr, "agcsc: line %d: more sets or bindings than there is room for\n", line_number);
				return 1;
			}
			bindings[a][binding_count[a]++] = (VkDescriptorSetLayoutBinding){ .binding = b, .descriptorType = c, .descriptorCount = d, .stageFlags = e };
			if (a + 1 > set_count) {
				set_count = a + 1;
			}
		} else if (sscanf(line, "push %u %u", &a, &b) == 2) {
			push = (VkPushConstantRange){ .stageFlags = b, .offset = 0, .size = a };
		} else if (sscanf(line, "colors %u", &a) == 1) {
			colors = a > 8 ? 8 : a;
		} else if (sscanf(line, "views %u", &a) == 1) {
			views = a > 6 ? 6 : a;
		} else if (sscanf(line, "constants %u", &a) == 1) {
			if (a >= MAX_SETS || binding_count[a] != 0) {
				fprintf(stderr, "agcsc: line %d: the constants' set is not one with nothing else\n", line_number);
				return 1;
			}
			char number[16];
			snprintf(number, sizeof number, "%u", a);
			setenv("RADV_SPEC_CONSTANT_SET", number, 1);
			bindings[a][binding_count[a]++] = (VkDescriptorSetLayoutBinding){ .binding = 0, .descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, .descriptorCount = 1, .stageFlags = VK_SHADER_STAGE_ALL };
			if (a + 1 > set_count) {
				set_count = a + 1;
			}
		} else if (line[0] != '\n' && line[0] != '#') {
			fprintf(stderr, "agcsc: line %d: not understood\n", line_number);
			return 1;
		}
	}
	fclose(request);

	VkApplicationInfo app = { .sType = VK_STRUCTURE_TYPE_APPLICATION_INFO, .apiVersion = VK_API_VERSION_1_3 };
	VkInstanceCreateInfo ici = { .sType = VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO, .pApplicationInfo = &app };
	VkInstance instance;
	check(vkCreateInstance(&ici, NULL, &instance), "instance");
	// Of the machine's devices, the one that is not there: the patched driver's, made to be the console's GPU.
	uint32_t count = 16;
	VkPhysicalDevice devices[16], physical = VK_NULL_HANDLE;
	vkEnumeratePhysicalDevices(instance, &count, devices);
	for (uint32_t i = 0; i < count && physical == VK_NULL_HANDLE; i++) {
		VkPhysicalDeviceProperties found;
		vkGetPhysicalDeviceProperties(devices[i], &found);
		if (getenv("AGCSC_PRINT_DEVICE")) {
			fprintf(stderr, "agcsc: device %s\n", found.deviceName);
		}
		if (strstr(found.deviceName, "Null hardware") && strstr(found.deviceName, "NAVI21")) {
			physical = devices[i];
		}
	}
	if (physical == VK_NULL_HANDLE) {
		fprintf(stderr, "agcsc: no device of the patched driver's (is AGCSC_ICD its .json file?)\n");
		return 1;
	}
	float priority = 1;
	VkDeviceQueueCreateInfo qi = { .sType = VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO, .queueCount = 1, .pQueuePriorities = &priority };
	// Everything the device can do is asked for, so that no shader is refused for what it uses, but the checks of
	// every access to a buffer, which would be compiled into the code.
	const char *extensions[] = { "VK_EXT_descriptor_buffer", "VK_EXT_vertex_input_dynamic_state" };
	VkPhysicalDeviceVertexInputDynamicStateFeaturesEXT vid = { .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VERTEX_INPUT_DYNAMIC_STATE_FEATURES_EXT };
	VkPhysicalDeviceDescriptorBufferFeaturesEXT dbf = { .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_DESCRIPTOR_BUFFER_FEATURES_EXT, .pNext = &vid };
	VkPhysicalDeviceVulkan13Features v13 = { .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_3_FEATURES, .pNext = &dbf };
	VkPhysicalDeviceVulkan12Features v12 = { .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_2_FEATURES, .pNext = &v13 };
	VkPhysicalDeviceVulkan11Features v11 = { .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_1_FEATURES, .pNext = &v12 };
	VkPhysicalDeviceFeatures2 features = { .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2, .pNext = &v11 };
	vkGetPhysicalDeviceFeatures2(physical, &features);
	features.features.robustBufferAccess = 0;
	v13.robustImageAccess = 0;
	dbf.descriptorBufferCaptureReplay = 0;
	if (!dbf.descriptorBuffer || !vid.vertexInputDynamicState) {
		fprintf(stderr, "agcsc: the device has no descriptor buffers or no dynamic vertex input\n");
		return 1;
	}
	VkDeviceCreateInfo di = { .sType = VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO, .pNext = &features, .queueCreateInfoCount = 1, .pQueueCreateInfos = &qi, .enabledExtensionCount = 2, .ppEnabledExtensionNames = extensions };
	VkDevice device;
	check(vkCreateDevice(physical, &di, NULL, &device), "device");

	for (int i = 0; i < stage_count; i++) {
		size_t size;
		uint32_t *words = load(sources[i].path, &size);
		VkShaderModuleCreateInfo mi = { .sType = VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO, .codeSize = size, .pCode = words };
		VkShaderModule module;
		check(vkCreateShaderModule(device, &mi, NULL, &module), "module");
		stages[i] = (VkPipelineShaderStageCreateInfo){ .sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, .stage = sources[i].stage, .module = module, .pName = "main" };
	}

	char path[4096];
	snprintf(path, sizeof path, "%s/layout.txt", argv[2]);
	FILE *layout_file = fopen(path, "w");
	if (!layout_file) {
		fprintf(stderr, "agcsc: cannot write %s\n", path);
		return 1;
	}
	PFN_vkGetDescriptorSetLayoutSizeEXT layout_size = (PFN_vkGetDescriptorSetLayoutSizeEXT)vkGetDeviceProcAddr(device, "vkGetDescriptorSetLayoutSizeEXT");
	PFN_vkGetDescriptorSetLayoutBindingOffsetEXT binding_offset = (PFN_vkGetDescriptorSetLayoutBindingOffsetEXT)vkGetDeviceProcAddr(device, "vkGetDescriptorSetLayoutBindingOffsetEXT");
	VkPhysicalDeviceDescriptorBufferPropertiesEXT sizes = { .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_DESCRIPTOR_BUFFER_PROPERTIES_EXT };
	VkPhysicalDeviceProperties2 properties = { .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2, .pNext = &sizes };
	vkGetPhysicalDeviceProperties2(physical, &properties);
	VkDescriptorSetLayout sets[MAX_SETS];
	uint32_t dynamic_count = 0;
	for (uint32_t s = 0; s < set_count; s++) {
		VkDescriptorSetLayoutCreateInfo li = { .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO, .flags = VK_DESCRIPTOR_SET_LAYOUT_CREATE_DESCRIPTOR_BUFFER_BIT_EXT, .bindingCount = binding_count[s], .pBindings = bindings[s] };
		check(vkCreateDescriptorSetLayout(device, &li, NULL, &sets[s]), "set layout");
		VkDeviceSize size = 0;
		layout_size(device, sets[s], &size);
		fprintf(layout_file, "set %u size %llu\n", s, (unsigned long long)size);
		// The driver gives the buffers with a dynamic offset their places in the order of their bindings' numbers,
		// a set after another.
		for (uint32_t next = 0, left = binding_count[s]; left;) {
			uint32_t b = MAX_BINDINGS;
			for (uint32_t i = 0; i < binding_count[s]; i++) {
				if (bindings[s][i].binding >= next && (b == MAX_BINDINGS || bindings[s][i].binding < bindings[s][b].binding)) {
					b = i;
				}
			}
			if (b == MAX_BINDINGS) {
				break;
			}
			next = bindings[s][b].binding + 1;
			left--;
			VkDeviceSize offset = 0, stride = 0;
			long long dynamic = -1;
			binding_offset(device, sets[s], bindings[s][b].binding, &offset);
			switch (bindings[s][b].descriptorType) {
				case VK_DESCRIPTOR_TYPE_SAMPLER:
					stride = sizes.samplerDescriptorSize;
					break;
				case VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER:
					stride = sizes.combinedImageSamplerDescriptorSize;
					break;
				case VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE:
					stride = sizes.sampledImageDescriptorSize;
					break;
				case VK_DESCRIPTOR_TYPE_STORAGE_IMAGE:
					stride = sizes.storageImageDescriptorSize;
					break;
				case VK_DESCRIPTOR_TYPE_UNIFORM_TEXEL_BUFFER:
					stride = sizes.uniformTexelBufferDescriptorSize;
					break;
				case VK_DESCRIPTOR_TYPE_STORAGE_TEXEL_BUFFER:
					stride = sizes.storageTexelBufferDescriptorSize;
					break;
				case VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER:
					stride = sizes.uniformBufferDescriptorSize;
					break;
				case VK_DESCRIPTOR_TYPE_STORAGE_BUFFER:
					stride = sizes.storageBufferDescriptorSize;
					break;
				case VK_DESCRIPTOR_TYPE_INPUT_ATTACHMENT:
					stride = sizes.inputAttachmentDescriptorSize;
					break;
				case VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC:
				case VK_DESCRIPTOR_TYPE_STORAGE_BUFFER_DYNAMIC:
					dynamic = dynamic_count;
					dynamic_count += bindings[s][b].descriptorCount;
					break;
				default:
					fprintf(stderr, "agcsc: set %u binding %u: a descriptor of type %u is not one that is laid out\n", s, bindings[s][b].binding, bindings[s][b].descriptorType);
					return 1;
			}
			fprintf(layout_file, "binding %u %u offset %llu type %u count %u stride %llu dynamic %lld\n", s, bindings[s][b].binding, (unsigned long long)offset,
					bindings[s][b].descriptorType, bindings[s][b].descriptorCount, (unsigned long long)stride, dynamic);
		}
	}
	fclose(layout_file);
	VkPipelineLayoutCreateInfo pli = { .sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO, .setLayoutCount = set_count, .pSetLayouts = sets, .pushConstantRangeCount = push.size ? 1 : 0, .pPushConstantRanges = &push };
	VkPipelineLayout layout;
	check(vkCreatePipelineLayout(device, &pli, NULL, &layout), "pipeline layout");

	VkPipeline pipeline;
	if (compute) {
		VkComputePipelineCreateInfo ci = { .sType = VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO, .flags = VK_PIPELINE_CREATE_DESCRIPTOR_BUFFER_BIT_EXT, .stage = stages[0], .layout = layout };
		check(vkCreateComputePipelines(device, VK_NULL_HANDLE, 1, &ci, NULL, &pipeline), "compute pipeline");
		return 0;
	}

	VkAttachmentDescription attachments[9];
	VkAttachmentReference references[9];
	VkPipelineColorBlendAttachmentState blends[8];
	for (int i = 0; i < colors; i++) {
		attachments[i] = (VkAttachmentDescription){ .format = VK_FORMAT_R32G32B32A32_SFLOAT, .samples = 1, .loadOp = VK_ATTACHMENT_LOAD_OP_LOAD, .storeOp = VK_ATTACHMENT_STORE_OP_STORE, .initialLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, .finalLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL };
		references[i] = (VkAttachmentReference){ i, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL };
		blends[i] = (VkPipelineColorBlendAttachmentState){ .colorWriteMask = 0xF };
	}
	attachments[colors] = (VkAttachmentDescription){ .format = VK_FORMAT_D32_SFLOAT_S8_UINT, .samples = 1, .loadOp = VK_ATTACHMENT_LOAD_OP_LOAD, .storeOp = VK_ATTACHMENT_STORE_OP_STORE, .stencilLoadOp = VK_ATTACHMENT_LOAD_OP_LOAD, .stencilStoreOp = VK_ATTACHMENT_STORE_OP_STORE, .initialLayout = VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL, .finalLayout = VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL };
	references[colors] = (VkAttachmentReference){ colors, VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL };
	VkSubpassDescription subpass = { .pipelineBindPoint = VK_PIPELINE_BIND_POINT_GRAPHICS, .colorAttachmentCount = colors, .pColorAttachments = references, .pDepthStencilAttachment = &references[colors] };
	uint32_t view_mask = (1u << views) - 1;
	VkRenderPassMultiviewCreateInfo multiview = { .sType = VK_STRUCTURE_TYPE_RENDER_PASS_MULTIVIEW_CREATE_INFO, .subpassCount = 1, .pViewMasks = &view_mask };
	VkRenderPassCreateInfo ri = { .sType = VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO, .pNext = views ? &multiview : NULL, .attachmentCount = colors + 1, .pAttachments = attachments, .subpassCount = 1, .pSubpasses = &subpass };
	VkRenderPass pass;
	check(vkCreateRenderPass(device, &ri, NULL, &pass), "render pass");

	VkPipelineInputAssemblyStateCreateInfo assembly = { .sType = VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO, .topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST };
	VkPipelineViewportStateCreateInfo viewport = { .sType = VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO, .viewportCount = 1, .scissorCount = 1 };
	VkPipelineRasterizationStateCreateInfo raster = { .sType = VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO, .polygonMode = VK_POLYGON_MODE_FILL, .cullMode = VK_CULL_MODE_NONE, .lineWidth = 1 };
	VkPipelineMultisampleStateCreateInfo multisample = { .sType = VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO, .rasterizationSamples = 1 };
	VkPipelineDepthStencilStateCreateInfo depth = { .sType = VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO };
	VkPipelineColorBlendStateCreateInfo blend = { .sType = VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO, .attachmentCount = colors, .pAttachments = blends };
	VkDynamicState dynamics[] = { VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR, VK_DYNAMIC_STATE_VERTEX_INPUT_EXT, VK_DYNAMIC_STATE_PRIMITIVE_TOPOLOGY,
		VK_DYNAMIC_STATE_CULL_MODE, VK_DYNAMIC_STATE_FRONT_FACE, VK_DYNAMIC_STATE_DEPTH_TEST_ENABLE, VK_DYNAMIC_STATE_DEPTH_WRITE_ENABLE, VK_DYNAMIC_STATE_DEPTH_COMPARE_OP,
		VK_DYNAMIC_STATE_STENCIL_TEST_ENABLE, VK_DYNAMIC_STATE_STENCIL_OP, VK_DYNAMIC_STATE_DEPTH_BIAS, VK_DYNAMIC_STATE_BLEND_CONSTANTS, VK_DYNAMIC_STATE_STENCIL_REFERENCE,
		VK_DYNAMIC_STATE_STENCIL_COMPARE_MASK, VK_DYNAMIC_STATE_STENCIL_WRITE_MASK, VK_DYNAMIC_STATE_LINE_WIDTH };
	VkPipelineDynamicStateCreateInfo dynamic = { .sType = VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO, .dynamicStateCount = sizeof dynamics / sizeof dynamics[0], .pDynamicStates = dynamics };
	VkGraphicsPipelineCreateInfo pi = { .sType = VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO, .flags = VK_PIPELINE_CREATE_DESCRIPTOR_BUFFER_BIT_EXT, .stageCount = stage_count, .pStages = stages, .pInputAssemblyState = &assembly, .pViewportState = &viewport, .pRasterizationState = &raster, .pMultisampleState = &multisample, .pDepthStencilState = &depth, .pColorBlendState = &blend, .pDynamicState = &dynamic, .layout = layout, .renderPass = pass };
	check(vkCreateGraphicsPipelines(device, VK_NULL_HANDLE, 1, &pi, NULL, &pipeline), "graphics pipeline");
	return 0;
}
