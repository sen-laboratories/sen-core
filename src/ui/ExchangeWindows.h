/*
 * SPDX-License-Identifier: MIT
 * SPDX-FileCopyrightText: 2026 SEN Labs e.U.
 */
#pragma once

#include <String.h>
#include <View.h>
#include <Window.h>

#include <atomic>
#include <memory>
#include <string>
#include <vector>

#include "ContextList.h"
#include "Worker.h"
#include "../exchange/Exchange.h"

class BButton;
class BView;
class BFilePanel;
class BCheckBox;
class BMenuField;
class BRadioButton;
class BStringView;
class BTextControl;
class RelationHandler;
class SenConfigHandler;

namespace sen {
namespace ui {

/**
 * A line of status: a round mark (green with a tick: all is well; orange with an exclamation mark: look at it) and the text. The mark is drawn, so that it does not depend on a
 * font that has the symbols.
 */
class StatusLine : public BView {
public:
	enum Level { kGood, kWarning };

					StatusLine(const char* name);

	void			Set(Level level, const char* text);
	virtual void	AttachedToWindow();
	virtual void	Draw(BRect updateRect);
	virtual BSize	MinSize();
	virtual BSize	PreferredSize();

private:
	float			_Side() const;

	Level			fLevel;
	BString			fText;
};


/**
 * The Export item of the Deskbar menu: what to export (the current context, or the contexts that are chosen in a list with check boxes) and into which file. The file is N-Quads
 * (RDF 1.1, `.sen.nq`) or JSON-LD (`.sen.jsonld`), which every RDF tool reads and the `gts` tool packs into a `.gts` file. The work is done by a worker (Worker.h), the window says what it is doing and can cancel it.
 */
class ExportWindow : public BWindow {
public:
					ExportWindow(SenConfigHandler* config, RelationHandler* relations);
	virtual			~ExportWindow();

	virtual void	MessageReceived(BMessage* message);
	virtual bool	QuitRequested();

private:
	void			_Update();
	void			_Browse();
	void			_Export();
	bool			_JsonLd() const;
	void			_FormatChanged();
	access::Levels	_Levels() const;

	SenConfigHandler*	fConfig;
	RelationHandler*	fRelations;
	BRadioButton*		fCurrentOption;
	BRadioButton*		fSelectedOption;
	ContextList*		fList;
	BTextControl*		fPath;
	BButton*			fBrowse;
	BMenuField*			fFormat;			///< N-Quads (.sen.nq) or JSON-LD (.sen.jsonld)
	BTextControl*		fAuthor;			///< who shares, for the credits
	BMenuField*			fLicense;			///< under which licence
	BStringView*		fCredits;			///< what was written about the credits, and what is missing in them
	BCheckBox*			fContent;			///< the bytes of the files go with the export (into a folder beside the file)
	BCheckBox*			fLevels[3];			///< which access levels go into the export (public, restricted, private)
	BButton*			fCancel;
	BButton*			fExport;
	BStringView*		fStatus;
	BFilePanel*			fPanel;
	Worker*				fWorker;
	std::string			fCurrentContext;
	bool				fBusy;
	std::shared_ptr<std::atomic<bool> >	fCancelRequested;	///< shared with the job, which may outlive the window
};


/**
 * The Import item: the file to read (N-Quads), and into which context: the current one, one that is chosen in the list, or a new one that has a name suggested from the name of the
 * file or the title that the data has. The options are exclusive, and what belongs to an option is there only when it is chosen.
 */
class ImportWindow : public BWindow {
public:
					ImportWindow(SenConfigHandler* config, RelationHandler* relations);
	virtual			~ImportWindow();

	virtual void	MessageReceived(BMessage* message);
	virtual bool	QuitRequested();
	/** the ontologies are checked again when the user comes back (from installing them) */
	virtual void	WindowActivated(bool active);

private:
	void			_Update();
	void			_Browse();
	void			_Read(const entry_ref& file);
	/** compares the ontologies that the file names with the installed ones; shows what is missing, with the button that installs them */
	void			_CheckOntologies();
	void			_InstallOntologies();
	void			_Import();

	SenConfigHandler*	fConfig;
	RelationHandler*	fRelations;
	BTextControl*		fPath;
	BButton*			fBrowse;
	BRadioButton*		fCurrentOption;
	BRadioButton*		fSelectedOption;
	BRadioButton*		fNewOption;
	ContextList*		fList;
	BTextControl*		fNewName;
	BCheckBox*			fContent;			///< the files are made with their bytes, if the export brought them (shown only then)
	BButton*			fCancel;
	BButton*			fImport;
	BStringView*		fStatus;
	BStringView*		fDetails;			///< what of the file is left out
	BStringView*		fRights;			///< who shares the data, and on what terms
	StatusLine*			fOntologies;		///< "All ontologies available.", or "2 ontologies missing: ..."
	BButton*			fInstall;			///< opens Terminal with pkgman for them
	std::vector<std::string> fMissingPackages;
	BFilePanel*			fPanel;
	Worker*				fWorker;
	std::string			fCurrentContext;
	std::string			fSuggested;			///< the name that was suggested for a new context (it is replaced by the next suggestion, a name that was typed is not)
	std::shared_ptr<exchange::Dataset>	fDataset;	///< what the file holds, once it is read (the job keeps it while it runs)
	bool				fBusy;
	std::shared_ptr<std::atomic<bool> >	fCancelRequested;	///< shared with the job, which may outlive the window
};

}	// namespace ui
}	// namespace sen
