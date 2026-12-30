/*
 * SPDX-License-Identifier: MIT
 * SPDX-FileCopyrightText: 2026 SEN Labs e.U.
 */
#pragma once

#include <Window.h>

#include <atomic>
#include <memory>
#include <string>
#include <vector>

#include "AccessApply.h"

class BButton;
class BCheckBox;
class BRadioButton;
class BStringView;

namespace sen {
namespace access {

/** What the dialog says about one level: the words of the schema. */
struct LevelText {
	Level		level;
	std::string	text;			///< `Public`
	std::string	description;	///< a sentence about what it means; empty if the ontology is not installed
};

/** What the dialog shows besides the files: the label of the attribute and the levels, from the type of the files in the MIME database (the ontology). */
struct Vocabulary {
	std::string				label;		///< `Access Rights`
	std::vector<LevelText>	levels;		///< in the order of the schema
};

/** Reads the vocabulary for the type of the first of the refs (its semantic type, its type and their supertypes, else the supertypes of SEN); falls back to the plain words. */
Vocabulary VocabularyFor(const std::vector<entry_ref>& refs);


/**
 * The dialog: the three levels as radio buttons, each with its description, a check box to do the same for everything inside the folders that are chosen (only if there is a folder),
 * and Set. The work runs in a thread of its own so that a big folder does not freeze the window.
 */
class AccessWindow : public BWindow {
public:
					AccessWindow(const std::vector<entry_ref>& refs);
	virtual			~AccessWindow();

	virtual void	MessageReceived(BMessage* message);
	virtual bool	QuitRequested();

	/** Chooses the level (and whether it goes into folders) and applies it at once, as if Apply were pressed (the window locked). */
	void			Apply(Level level, bool recursive);

private:
	void			_Update();
	void			_Set();
	Level			_Chosen() const;
	static int32	_Work(void* data);

	std::vector<entry_ref>	fRefs;
	Vocabulary				fVocabulary;
	BRadioButton*			fRadio[3];
	BCheckBox*				fRecursive;		///< NULL without a folder
	BStringView*			fStatus;
	BButton*				fCancel;
	BButton*				fSet;
	bool					fBusy;
	bool					fMixed;			///< the files have different levels now: nothing is chosen at first
	thread_id				fThread;
	std::shared_ptr<std::atomic<bool> >	fStop;
};

}	// namespace access
}	// namespace sen
