# UCS workbook reader

The reader uses the ZIP reader from [miniz 3.0.2](https://github.com/richgel999/miniz/tree/3.0.2)
and [TinyXML-2 11.0.0](https://github.com/leethomason/tinyxml2/tree/11.0.0).
The source files and licenses come from the corresponding releases. The local
`miniz_export.h` replaces the generated export header for static linking.
The build excludes ZIP writing, compression and file I/O in miniz.
