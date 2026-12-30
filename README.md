<p align="center">
  <img src="images/sen-core_logo.jpg" alt="SEN Core Logo" width=360"/>
</p>

<h1 align="center">SEN Core - Semantic Extensions Native</h1>

<p align="center">
  This repository contains the main module of SEN and implements the SEN server, a lightweight server process
  for Haiku, acting as the foundation of the semantic layer and integrating with the file system.
</p>

## Install

The package is in the SEN Labs repository, [Kiri](https://kiri.sen-labs.org):

```
> pkgman add-repo https://kiri.sen-labs.org/x86_64
> pkgman install sen_core sen_plugins akita
```

The server starts with the next session (start it now with `sen start`); its item appears in the Deskbar. The package brings the core ontology
(`sen_ontology_core`, from [sen-oni](https://github.com/sen-laboratories/sen-oni)) with it. `sen_plugins` brings the plugins of SENSEI (extract relations from PDF, Markdown and source code files, open them). The other ontologies are packages, too
(`pkgman install sen_ontology_books`, ...): the server has the installer `sen_oni` put the ontologies of the packages into the MIME database when it
starts and whenever a package is added or removed (log: `~/config/settings/sen/ontologies-update.log`).

## Build

Needs the SEN API headers ([sento](https://github.com/sen-laboratories/sento), `./install.sh`), the generated ontology headers
([sen-oni](https://github.com/sen-laboratories/sen-oni), `./install-headers.sh`) and the HaikuPorts packages `spdlog_devel` and `libfmt_devel`.

```
> make
```

## Run

```
> bin/sen_server &
```

The log level is set with the environment variable `SEN_LOG_LEVEL` (`trace`, `debug`, `info`, `warning`, `error`, `off`). The server needs the
core ontology installed (`sen-oni`: `./scripts/oni.sh ontologies/core`), which also creates the BFS indices on all mounted volumes; the server checks
them on every volume at start and when a volume is mounted. `create-sen-indices.sh` makes the indices of a system, `repair-sen-indices.sh` (`sen repair`, the Repair button of *Check & Repair* in the SEN menu, the command message `sen::cmd::kRepairIndices`)
makes damaged ones again: an index that does not find files that have the attribute, or stops at an entry of a deleted file (after a crash or a forced stop), is removed, created and
the attribute of the SEN objects written again (`sen::stats::RepairIndices`).

### The log, and reporting a problem

The server logs to `~/config/settings/sen/sen_server.log`; each start begins a new file and keeps the two before. *Send server log…* in the SEN menu packs these logs, the log of the last ontology update,
the newest debug report of a crash and the versions of Haiku and SEN into a zip file on the Desktop, and then opens a message in Mail with the file attached, or a new issue on GitHub to which you attach it.
Nothing is sent until you send it, and the log names files on your computer, so look through it first. When the server has crashed (Haiku wrote a `sen_server-….report` to the Desktop) the server that starts
after it asks the same question. The release is built with optimisation, so the stack trace of such a report says little; the log is what helps most.

### The Deskbar item

<img src="images/sen-settings-logo.jpg" alt="SEN Settings" width="180" align="right"/>

The server adds an item with the SEN knot to the Deskbar, like the mail server does (`src/deskbar`): a click opens the query with all SEN objects (with the SEN key, Command: the graph of the objects and relations, see below), the
menu gives access to contexts, the **Library** of the current context (below the Context menu: its folders and what is in them, nested as far as you go; choosing the Library itself opens its folder), **Add Journal Entry…** (with the notes plugin: today's page of the journal of the current context, made from a template if there is none yet: the template that the rules of the journal's settings pick for now, else the default one, shown in bold; its submenu has the others), classifications (a menu per type: choosing one shows what it classifies, choosing the menu itself opens the folder of the type in the current context, else the one of the default context), the Info and Check windows, the ontologies, the graph and the Settings, and has Send server log, Restart SEN Server, Restart Akita, About and Quit. Most windows are shown by the
server (the item only sends messages, `src/ui`); the Settings window is the application **SEN Settings** (the command `sen_settings`, `src/settings`) that the server starts: a tree of Core and the plugins, and the form of Shoji for the selected one (sen_core requires Shoji for it; a Shoji that is too old says so in the window). Core's settings come from the server (`kCoreSettings`, `kCoreSettingsSet`, `src/config/CoreSettings.cpp`), those of a plugin from the plugin itself (`sensei::cmd::kSettings`): the window never reads or writes a settings file, the statistics are shared with the command line (`src/stats`). The Context menu lists the contexts (the folders in `~/config/settings/sen/contexts`, with their icon, the current one marked; choosing one makes it the current one), the
Ontologies menu the installed ones with their icon, each opening down to its types and their attributes.

The **Plugins** menu has a submenu for each feature that plugins offer (*Enrich*, *Extract*, *Identify*, *Navigate*, *Search*, and *Other* for one that offers none), with the plugins of that feature by name only (the "SEN" or "SENSEI" in front and the description in parentheses of the short info are left out; a plugin that has several features is in each menu): choosing one shows its About window. Choosing the menu of a feature opens the query with the plugins that offer it (*Enrich* shows all plugins that enrich; *Other* is no feature and opens nothing). Choosing *Plugins* itself opens the query with all installed plugins, with their version and what they do as columns (the Info window lists them, too).

Quit stops the server as a service of the launch daemon (`launch_roster stop`: the daemon starts a service again when it just quits); `sen start` or the next login starts it.
Restart quits it and lets the daemon start it again, or, for a server that was started by hand, a command of its own.

### The graph

*Graph...* in the menu, or Command+click on the knot, opens the graph of the objects and their relations (`src/graph/GraphData` reads it from the attributes, `src/ui/GraphWindow` shows it, the layout and the SVG are in `SenGraph.h` of
sento): dots and lines, round thumbnails in the dots when zoomed in (`Media:Thumbnail`, `src/graph/NodePicture.h`), zoom, selection, export of the view and of a selection as SVG, a dark look that is remembered (`SEN:darkMode` in the settings). It opens centred on a file when one is given (Akita: Command+double click) or
selected in Akita. *Sync with Akita* follows the folder and selection there (the window observes Akita, `sen::cmd::kSelectionNotice`) and shows there what is clicked (`kShowFile`). See the [user guide](https://github.com/sen-laboratories/sento/blob/main/docs/user-guide.md#the-graph).

The environment variable `SEN_NO_DESKBAR=1` keeps a server that is started for a test out of the Deskbar (the knot is loaded from the file of the server: a second version of it would put a second image of the same classes
into the Deskbar).

### The `sen` command

`./create-sen-wrapper.sh` makes the command `sen` (in `~/config/non-packaged/bin`; the package does it as a post-install step): a wrapper around the
server for the options that print information and exit, which need no running server.

```
> sen start           # the server, detached (sen alone starts it in the terminal), and sen stop to quit it
> sen version         # SEN Server 1.0.0 development (2026-10-11, build 0)
> sen info            # the number of SEN objects, types and relations
> sen types           # the types and relations as a tree, with the number of files
> sen check           # duplicate SEN:IDs, types that are not installed, missing or damaged indices
> sen repair          # make damaged indices of SEN again (--force: all of them, --deep: write every file of the volumes, slow)
> sen migrate         # the changes to your data that this version needs (renamed relation types...): done and to do; --dry-run only counts
```

(`sen_server --version`, `--info`, `--types`, `--check`, `--repair`, `--migrate` do the same.)

### Migrations

What SEN keeps in the attributes of your files outlives the programs that wrote it. When a version renames a relation type, the files that have it stay as they are, so
the server runs **migration steps** when it starts (`src/migrations/Migrations.h`): numbered, safe and idempotent (a step that is run again changes nothing more), each
one recorded in the settings (`SEN:dataVersion`) when it is complete; one that could not change everything is tried again at the next start. `sen migrate` shows
which steps are done and which are to do. A step only moves what an older SEN made, never what other programs keep (no attribute of People or BePDF is touched), and
anything that adds to what other programs keep is an **optional step**, with a question.

To add one: a function in `Migrations.cpp` that does the work and returns what it changed, a line in `Steps()` with the next number (never reuse one), and a check in
`tests/vm/MigrationTest.cpp` (`tests/vm/migrations.sh` runs it in the Haiku VM). Renaming a relation type is `RenameRelationTypes()`: the first step does it for
`person.knows`, which is `person` (PersonalRelation) since beta 4.

**Optional steps** (the contacts of People): the server asks once, when it has something to do ("SEN found 12 contacts of the People application... Add these attributes now?", *Not now* asks again at the next start, *Never* is remembered in the settings as `SEN:migration:<name>`). The step `people-attributes` adds the standard attributes (`foaf:name`, `foaf:nick`, `foaf:mbox`, `foaf:phone`, `foaf:homepage`, `vcard:category`) to the files of `application/x-person` from what People keeps (`META:name`, ...): it only adds where the new attribute is missing, so a name that you edited in Shoji stays, and nothing of People's is changed or removed (People, Mail and the other programs find their data as before). `sen migrate person` (or `sen migrate application/x-person`) does it on request, `--dry-run` counts; the optional steps are named by their short name or their file type, so a next one is a line in `OptionalSteps()`, not a new command. A package could not do this: its script runs once for the system, inside the activation, without a way to ask the user.

## Package

```
> ./build.sh      # the release build (optimised, no debugging code); ./build.sh debug for a debug build
> ./package.sh    # sen_core-<version>-<arch>.hpkg
```

To publish it, copy the package to `x86_64/packages/` of [Kiri](https://github.com/sen-laboratories/kiri) (one version per package: the old one is removed) and push;
the workflow of that repository makes the index.

The version comes from the application resource (`src/resources/sen_server.rdef`): a development build is a pre-release (`1.0.0~dev`). The package has the server
and the command `sen` in `bin`, a job for the launch daemon that starts the server with the session (`data/user_launch`), the script that repairs
the indices (`data/sen-core/create-sen-indices.sh`) and the documentation. It needs `spdlog` and `libfmt` from HaikuPorts.

## Support

SEN is free and open source. If it is useful to you, you can [support the project](docs/support.html) with a donation through Liberapay (no account with
a code hosting service needed); the same page opens from the About window of the Deskbar menu.

## Usage

Use the SENryu Tracker ([senryu](https://github.com/sen-laboratories/senryu), the Tracker with the SEN menus) to navigate related files with the context menu
"Open Related..." and "Open contained...", and to edit relations by working with the files of a relation view.

Together with the ontologies in [ONI](https://github.com/sen-laboratories/sen-oni) you can start to explore a semantic desktop, managing all your real-world and virtual objects,
abstract entities and ideas as files. How it works inside, and the message protocol, is described in the
[developer guide](https://github.com/sen-laboratories/sento/blob/main/docs/developer-guide.md).

## Tests

The tests run on a Haiku (a VM is fine), see [tests/vm](tests/vm): `run.sh relations.sh` sends the relation commands to a live server and checks the attributes on disk,
**Plugins do not hold the server up.** Every plugin has a channel of its own, a looper with its own thread and message queue (`src/plugins/PluginChannels.cpp`): a request that needs a plugin (what is nearby a place, from a web service, the relations that an extractor works out) is taken over by the channel of that plugin and answered from there, while the thread of the server goes on with the other clients and with what the plugins send meanwhile (a new file that is to be put into the current context). The files that are to be enriched wait in a queue for each plugin (`src/server/Enrichment.cpp`), one after the other for the same plugin and at the same time for different ones. `tests/vm/dynamic-relations.sh` has a navigator that takes four seconds and checks that the server answers meanwhile. **Lazy relations** (`SEN:lazy`, the citations of a paper) are worked out once by the plugin of their type and stored, with the items that are no files yet kept as pending items in the same attribute until they are opened (`src/relations/LazyRelations.cpp`, the developer guide of sento, `tests/vm/lazy-relations.sh`).

`run.sh e2e.sh` and `run.sh live.sh` test the server with the plugins and next to the Tracker, `run.sh perf.sh` times the lookup of ids. CI runs the relation tests. `sh tests/vm/graph.sh` (on the Haiku, no server needed; `GRAPH_DUMP=1` prints the nodes and relations) reads the graph like the
graph window does and checks that the files of the types have names in words and that the relations have labels.


## The Library of a context

What SEN or a plugin makes new (the people of the authors of a book, a movie, a label) does not go into the folder of the file that it was found for. Every context has a **Library**: the one of the default context is `~/Library` (the name of the folder is the setting *Library name* of the node SEN > Core in the settings window; an existing folder is not moved), that of another context `~/Library/<name>`, and a context can name another folder in the attribute `SEN:libraryPath` of its folder (an absolute path, or one that starts with `~/`). The Library has a folder for each entity type, named by the plural of the type (the slot `plural` of the root class Entity of the ontology: `People`, `Books`, `Movies`; the resource `SEN:PLURAL` of the type), else by the short description of the type. A program asks the server (`sen::cmd::kContextLibrary`, the header `SenLibrary.h` of sento: `sen::library::FolderFor(type, &folder)`), the folders are made when they are not there, and a program that gets no answer puts its entities where it did before. An entity is found again by its name and key (in the Library, and next to the file where earlier versions put it) and updated in place: the Library only decides where NEW ones are made. On the command line: `sen --library [--create] [--context <name>] [<type>]` prints the path (`sen --library person`). The code is `src/config/Library.cpp`, the tests `tests/vm/library.sh`. **Add new objects to the current context:** what is made new (a file that the file manager made, a relation, the entities that plugins make) gets an association relation to the context that is checked in the menu of SEN, as if it were locked (sticky) with the Shift key; the setting *Add new objects to the current context* (SEN > Core, on by default) switches that off, and then only what is locked is applied. The default context is every file and is never applied.

The folders that SEN makes as the Library of a context (`~/Library` and `~/Library/<name>`, not the folders of the types in it) get an icon of a folder with books, written to their attribute `BEOS:ICON` when they are made, or when they are asked for and have none (an icon that a folder has stays). The icon is **"Library Folder" by Matthew McClintock** ([HVIF Store](https://hvif-store.art/)) and is **not** under the license of SEN: it is a separate work under the **Design Science License**. It is shipped unchanged as a file of its own, `data/sen-core/icons/library-folder.hvif`, with its notice and the text of the license (`library-folder.COPYING`, in `data/icons/` of the sources), and the program reads it at run time from there; it is not compiled into the program. Changing the icon makes a derivative work that has to be published under that license, with another name and credit.
