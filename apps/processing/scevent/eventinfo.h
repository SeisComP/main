/***************************************************************************
 * Copyright (C) GFZ Potsdam                                               *
 * All rights reserved.                                                    *
 *                                                                         *
 * GNU Affero General Public License Usage                                 *
 * This file may be used under the terms of the GNU Affero                 *
 * Public License version 3.0 as published by the Free Software Foundation *
 * and appearing in the file LICENSE included in the packaging of this     *
 * file. Please review the following information to ensure the GNU Affero  *
 * Public License version 3.0 requirements will be met:                    *
 * https://www.gnu.org/licenses/agpl-3.0.html.                             *
 ***************************************************************************/


#ifndef SEISCOMP_APPLICATIONS_EVENTINFO_H__
#define SEISCOMP_APPLICATIONS_EVENTINFO_H__


#include <seiscomp/datamodel/origin.h>
#include <seiscomp/datamodel/magnitude.h>
#include <seiscomp/datamodel/event.h>
#include <seiscomp/datamodel/pick.h>
#include <seiscomp/datamodel/journalentry.h>
#include <seiscomp/datamodel/databasequery.h>
#include <seiscomp/datamodel/publicobjectcache.h>

#include "constraints.h"
#include "config.h"

#include <list>
#include <set>
#include <map>
#include <string>


namespace Seiscomp {
namespace Client {


DEFINE_SMARTPOINTER(EventInformation);

struct EventInformation : public Seiscomp::Core::BaseObject {
	using Cache = DataModel::PublicObjectCache;
	using PickCache = std::map<std::string, DataModel::PickPtr>;
	typedef std::multimap<std::string, DataModel::PickPtr> PickAssociation;

	EventInformation(Cache *cache, Config *cfg);

	EventInformation(Cache *cache, Config *cfg,
	                 DataModel::DatabaseQuery *q, const std::string &eventID,
	                 const std::string &self);

	EventInformation(Cache *cache, Config *cfg,
	                 DataModel::DatabaseQuery *q, DataModel::EventPtr &event,
	                 const std::string &self);

	~EventInformation();

	/**
	 * @brief Loads an event from the database.
	 * @param q The database query interface.
	 * @param eventID The publicID of the event.
	 * @param self The author of this application, used to evaluate journal
	 *             entries.
	 */
	void load(DataModel::DatabaseQuery *q,
	          const std::string &eventID,
	          const std::string &self);

	void load(DataModel::DatabaseQuery *q,
	          DataModel::EventPtr &event,
	          const std::string &self);

	void loadAssocations(DataModel::DatabaseQuery *q);

	/**
	 * @brief Counts the arrivals of an origin whose picks match the picks of
	 *        this event.
	 * @param q The database query interface used to load missing arrivals.
	 * @param o The origin to compare.
	 * @param cache Optional picks of \p o. If set, the picks of \p o are only
	 *              looked up there and not in the object cache.
	 * @return The number of matching picks.
	 */
	size_t matchingPicks(DataModel::DatabaseQuery *q, DataModel::Origin *o,
	                     const PickCache *cache);

	bool valid() const;

	bool associate(DataModel::Origin *o);
	bool associate(DataModel::FocalMechanism *fm);

	bool addJournalEntry(DataModel::JournalEntry *e, const std::string &self);

	bool setEventName(DataModel::JournalEntry *e, std::string &error);
	bool setEventOpComment(DataModel::JournalEntry *e, std::string &error);
	bool setFeltReport(DataModel::JournalEntry *e, std::string &error);

	void insertPick(DataModel::Pick *p);

	/**
	 * @brief Returns the key under which a pick is stored in \ref picks.
	 * @param p The pick.
	 * @return The key "network.station".
	 */
	static std::string pickKey(const DataModel::Pick *p);

	/**
	 * @brief Compares a pick by time with the picks of the same station and
	 *        short phase name.
	 * Used when eventAssociation.maximumMatchingArrivalTimeDiff >= 0. Honours
	 * eventAssociation.compareAllArrivalTimes.
	 * @param cfg The configuration providing the time window.
	 * @param p The pick to compare.
	 * @param ref The picks to compare with, grouped by pickKey().
	 * @return True if \p p matches the picks in \p ref within the configured
	 *         time window.
	 */
	static bool matchesByTime(const Config &cfg, const DataModel::Pick *p,
	                          const PickAssociation &ref);

	Cache                                 *cache;
	Config                                *cfg;

	bool                                   created{false};
	std::set<std::string>                  pickIDs;
	PickAssociation                        picks;
	DataModel::EventPtr                    event;
	DataModel::OriginPtr                   preferredOrigin;
	DataModel::FocalMechanismPtr           preferredFocalMechanism;
	DataModel::MagnitudePtr                preferredMagnitude;
	std::list<DataModel::JournalEntryPtr>  journal;

	Constraints                            constraints;

	bool                                   aboutToBeRemoved{false};
	bool                                   dirtyPickSet{false};
};


}
}


#endif
