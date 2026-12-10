// An extension whose library is a thasm program (.thasm) is run by this
// module: see thimble.c and gdhost.inc.

#include "register_types.h"

#include "core/extension/gdextension_library_loader.h"
#include "core/io/file_access.h"

extern "C" {
const char *thimble_open(const char *p_name, const void *p_data, uint64_t p_size);
uint8_t thimble_extension_init(void *p_get_proc_address, void *p_library, void *r_initialization);
}

// The program, which the engine runs one of, and its name.
static Vector<uint8_t> program;
static CharString program_name;

static Error thasm_open(const String &p_path, void *&r_library) {
	ERR_FAIL_COND_V_MSG(!program.is_empty(), ERR_ALREADY_IN_USE, vformat("Cannot load the thasm extension '%s': the engine runs one thasm program, which it has ('%s').", p_path, String::utf8(program_name.get_data())));
	Error err = OK;
	Vector<uint8_t> bytes = FileAccess::get_file_as_bytes(p_path, &err);
	ERR_FAIL_COND_V_MSG(err != OK, err, vformat("Cannot read the thasm extension '%s'.", p_path));
	CharString name = p_path.utf8();
	const char *wrong = thimble_open(name.get_data(), bytes.ptr(), bytes.size());
	ERR_FAIL_COND_V_MSG(wrong, ERR_CANT_OPEN, vformat("Cannot load the thasm extension '%s': %s.", p_path, String::utf8(wrong)));
	program = bytes;
	program_name = name;
	r_library = (void *)&thimble_open;
	return OK;
}

void initialize_thasm_module(ModuleInitializationLevel p_level) {
	if (p_level != MODULE_INITIALIZATION_LEVEL_CORE) {
		return;
	}
	GDExtensionLibraryLoader::Format format;
	format.open = thasm_open;
	format.entry = (GDExtensionInitializationFunction)thimble_extension_init;
	GDExtensionLibraryLoader::register_format("thasm", format);
}

void uninitialize_thasm_module(ModuleInitializationLevel p_level) {
}
