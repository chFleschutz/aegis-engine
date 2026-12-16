// aegis.assets.importers, the importers (GLOSSARY.md, "Importer"): the decoders that turn a source file into the data
// aegis.assets.data holds (glTF and OBJ models, images, mesh preprocessing, CPU mips), and importer(), the
// assets::Importer the development store calls on an import cache miss. The decoding libraries (fastgltf,
// tinyobjloader, stb_image, meshoptimizer, MikkTSpace) are linked here only, so a shipped game, which reads its pak
// and links no importer, leaves them out.
export module aegis.assets.importers;
export import :image_import;
export import :importer;
export import :mesh_preprocessor;
export import :model_import;
export import :texture_import;
