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


#ifndef SEISCOMP_APPLICATIONS_EVENTTOOL_H
#define SEISCOMP_APPLICATIONS_EVENTTOOL_H

#include <seiscomp/client/application.h>
#include <seiscomp/core/datetime.h>
#include <seiscomp/datamodel/publicobjectcache.h>
#include <seiscomp/datamodel/eventparameters.h>
#include <seiscomp/datamodel/journaling.h>
#include <seiscomp/wired/server.h>

#include <seiscomp/plugins/events/eventprocessor.h>
#include <seiscomp/plugins/events/scoreprocessor.h>

#define SEISCOMP_COMPONENT SCEVENT
#include <seiscomp/logging/log.h>

#include <memory>
#include <mutex>
#include <thread>

#include "eventinfo.h"
#include "config.h"
#ifdef SCEVENT_WITH_SQLITE3
#include "allocationstore.h"
#endif


namespace Seiscomp {

namespace DataModel {

class Pick;
class Magnitude;
class Origin;

}

namespace Client {


class EventTool : public Application {
	public:
		EventTool(int argc, char **argv);
		~EventTool();


	public:
		/**
		 * @brief Tries to associate the only origin in the EventParameters structure
		 *        and returns the eventID.
		 * No new eventID will be created if the origin cannot be associated with an
		 * event, unless \p allocate is true in which case a new eventID is reserved on
		 * behalf of the caller (typically a secondary instance asking the main instance
		 * for an ID). The reserved ID and the supplied origin are cached for
		 * eventIDSync.cacheRetention seconds so that a local origin matching the
		 * foreign one can later be assigned the same eventID.
		 * @param ep The input EventParameters to be checked. Only one origin is
		 *        allowed.
		 * @param allocate If true and the origin does not match any existing event,
		 *        reserve a new eventID and cache it. If false, behave as before.
		 * @return The eventID or an empty string.
		 */
		std::string tryToAssociate(const DataModel::EventParameters *ep,
		                           bool allocate = false);

		/**
		 * @brief Always reserves a brand-new, distinct eventID for the single
		 *        origin in \p ep, skipping the existing-event match entirely.
		 *
		 * This backs the /allocate REST endpoint. A secondary instance calls it
		 * (via that endpoint) for the EvSplitOrg and EvNewEvent paths, where a
		 * separate event must be formed even though the origin may still match an
		 * existing event. The reserved ID and origin are cached exactly as for
		 * tryToAssociate()'s allocation path.
		 * @param ep The input EventParameters. Only one origin is allowed.
		 * @return The freshly reserved eventID, or an empty string on failure.
		 */
		std::string allocateNewEventID(const DataModel::EventParameters *ep);


	protected:
		bool initConfiguration() override;
		bool validateParameters() override;

		bool init() override;
		bool run() override;
		void done() override;

		void handleNetworkMessage(const Client::Packet *msg) override;
		void handleMessage(Core::Message *msg) override;
		void handleTimeout() override;

		void addObject(const std::string&, DataModel::Object* object)  override;
		void updateObject(const std::string&, DataModel::Object* object)  override;
		void removeObject(const std::string&, DataModel::Object* object)  override;

		void printUsage() const;


	private:
		enum MatchResult {
			Nothing,
			Location,
			Picks,
			PicksAndLocation
		};

		enum DelayReason {
			SetPreferredFM
		};

		bool handleJournalEntry(DataModel::JournalEntry *);

		EventInformationPtr associateOriginCheckDelay(DataModel::Origin *);
		EventInformationPtr associateOrigin(DataModel::Origin *, bool allowEventCreation,
		                                    bool *createdEvent = nullptr,
		                                    const EventInformation::PickCache *pickCache = nullptr);
		void updatedOrigin(DataModel::Origin *, DataModel::Magnitude *, bool realOriginUpdate);

		EventInformationPtr associateFocalMechanismCheckDelay(DataModel::FocalMechanism *);
		EventInformationPtr associateFocalMechanism(DataModel::FocalMechanism *);
		void updatedFocalMechanism(DataModel::FocalMechanism *, bool realFMUpdate);

		MatchResult compare(EventInformation *info, DataModel::Origin *origin,
		                    const EventInformation::PickCache *cache = nullptr) const;

		EventInformationPtr createEvent(DataModel::Origin *origin,
		                                const std::string &reservedEventID = std::string());
		EventInformationPtr findMatchingEvent(DataModel::Origin *origin,
		                                      const EventInformation::PickCache *cache = nullptr) const;
		EventInformationPtr findAssociatedEvent(DataModel::Origin *origin);
		EventInformationPtr findAssociatedEvent(DataModel::FocalMechanism *fm);

		/**
		 * @brief Chooses the preferred origin and magnitude for an event.
		 * @param info The event.
		 * @param origin The origin which may become preferred.
		 * @param mag The magnitude which triggered the update, may be nullptr.
		 * @param realOriginUpdate True if the origin itself was updated, not only
		 *                         one of its magnitudes.
		 * @param refresh Force an event update even if nothing changed.
		 */
		void choosePreferred(EventInformation *info, DataModel::Origin *origin,
		                     DataModel::Magnitude *mag,
		                     bool realOriginUpdate = false,
		                     bool refresh = false);

		/**
		 * @brief Chooses the preferred focal mechanism for an event.
		 * @param info The event.
		 * @param fm The focal mechanism which may become preferred.
		 */
		void choosePreferred(EventInformation *info, DataModel::FocalMechanism *fm);

		/**
		 * @brief Selects the preferred origin again among all associated origins.
		 * @param info The event.
		 * @param refresh Force an event update even if nothing changed.
		 */
		void updatePreferredOrigin(EventInformation *info, bool refresh = false);
		void updatePreferredFocalMechanism(EventInformation *info);

		/**
		 * @brief Merges two events. The source event is deleted afterwards.
		 * @param target The event receiving the origins and focal mechanisms.
		 * @param source The event to merge into \p target.
		 * @return False if nothing has been done due to errors.
		 */
		bool mergeEvents(EventInformation *target, EventInformation *source);

		bool checkRegionFilter(const Config::RegionFilters &f, const DataModel::Origin *origin);

		/**
		 * @brief Returns the preferred magnitude for an origin.
		 * @param origin The origin.
		 * @return The preferred magnitude or nullptr.
		 */
		DataModel::Magnitude *preferredMagnitude(DataModel::Origin *origin);

		DataModel::Event *getEventForOrigin(const std::string &originID);
		DataModel::Event *getEventForFocalMechanism(const std::string &fmID);

		void cacheEvent(EventInformationPtr info);
		EventInformationPtr cachedEvent(const std::string &eventID);
		bool removeCachedEvent(const std::string &eventID);
		bool isEventCached(const std::string &eventID) const;
		void refreshEventCache(EventInformationPtr info);

		void removedFromCache(DataModel::PublicObject *);

		void updateEvent(EventInformation *info, bool = true);
		void updateRegionName(DataModel::Event *ev, DataModel::Origin *org);
		void cleanUpEventCache();

		bool hasDelayedEvent(const std::string &publicID,
		                     DelayReason reason) const;

		/**
		 * @brief Asks the configured eventID main instance which eventID to use
		 *        for an origin.
		 * Uses the main instance's /try-to-associate?allocate endpoint.
		 * @param origin The origin.
		 * @param picks Picks of \p origin known to the caller. If nullptr, they
		 *              are collected from the object cache. They are sent along
		 *              so that the main instance can match them against its own
		 *              origins.
		 * @return The main instance's eventID or an empty string on timeout,
		 *         error or 204 response.
		 */
		std::string queryMainForEventID(
			DataModel::Origin *origin,
			const EventInformation::PickCache *picks = nullptr
		);

		/**
		 * @brief Asks the configured eventID main instance to reserve a brand-new,
		 *        distinct eventID for an origin.
		 * Uses the main instance's /allocate endpoint, regardless of whether the
		 * origin matches an existing event. Used by the EvSplitOrg and EvNewEvent
		 * paths on a secondary instance.
		 * @param origin The origin.
		 * @param picks Picks of \p origin known to the caller. If nullptr, they
		 *              are collected from the object cache.
		 * @return The reserved eventID or an empty string on timeout, error or
		 *         204 response.
		 */
		std::string allocateMainEventID(
			DataModel::Origin *origin,
			const EventInformation::PickCache *picks = nullptr
		);

		/**
		 * @brief Shared implementation of queryMainForEventID() and
		 *        allocateMainEventID().
		 * Builds the EventParameters payload from \p origin and \p picks and
		 * POSTs it to \p endpoint on the configured main instance.
		 * @param origin The origin.
		 * @param picks Picks of \p origin. If nullptr, they are collected from
		 *              the object cache.
		 * @param endpoint The REST endpoint path including the query string.
		 * @return The eventID from the response or an empty string.
		 */
		std::string requestEventIDFromMain(
			DataModel::Origin *origin,
			const EventInformation::PickCache *picks,
			const std::string &endpoint
		);

		/**
		 * @brief Returns the eventID of a cached allocation whose foreign origin
		 *        matches an origin.
		 * The same time / distance / matching-picks criteria as for live events
		 * are used. The matched entry is kept (not removed) so its ID stays
		 * reserved and is never re-handed out by allocateEventID(); it is dropped
		 * explicitly via releaseAllocatedEventID() once a local event has been
		 * formed from it, or otherwise by TTL expiry. The caller must hold
		 * _associationMutex.
		 * @param origin The origin to match.
		 * @param picks Picks of \p origin if already known (e.g. sent by a
		 *              secondary instance). If nullptr, they are loaded from the
		 *              object cache when needed for time based pick comparison.
		 * @return The reserved eventID or an empty string if no match is found.
		 */
		std::string findAllocatedMatch(DataModel::Origin *origin,
		                               const EventInformation::PickCache *picks = nullptr);

		/**
		 * @brief Removes the reservation for an eventID from the in-memory cache.
		 * Called once a local event has actually been formed from a reserved ID
		 * (see findAllocatedMatch()): the event then guards the ID against
		 * re-allocation, so the reservation is no longer needed. Reservations
		 * handed to secondary instances via /allocate are not released this way
		 * and expire by TTL instead. No-op if the ID is not cached. The caller must
		 * hold _associationMutex.
		 * @param eventID The reserved eventID.
		 */
		void releaseAllocatedEventID(const std::string &eventID);

		/**
		 * @brief Looks up a reserved eventID in the persistent allocation store
		 *        (if configured).
		 * First tries a direct origin-publicID match (fast path), then a windowed
		 * epicenter/pick comparison over all stored origins around the incoming
		 * origin's time. The caller must hold _associationMutex.
		 * @param origin The origin to match.
		 * @param picks Picks of \p origin if already known. If nullptr, they are
		 *              loaded from the object cache when needed for time based
		 *              pick comparison.
		 * @return The reserved eventID or an empty string if no match is found
		 *         or no store is configured.
		 */
		std::string findPersistedMatch(
			DataModel::Origin *origin,
			const EventInformation::PickCache *picks);

		/**
		 * @brief Persists a reservation to the allocation store, if configured.
		 * Stores the origin time, eventID, origin publicID and the origin/picks
		 * serialized as SCML. The caller must hold _associationMutex.
		 * @param eventID The reserved eventID.
		 * @param ep The EventParameters holding the origin and its picks.
		 */
		void persistAllocation(const std::string &eventID,
		                       const DataModel::EventParameters *ep);

		/**
		 * @brief Reserves an eventID for an origin.
		 * Reuses an existing reservation for the same foreign origin (in-memory or
		 * persisted, for idempotent re-requests) or allocates a fresh one, caching
		 * and persisting it. Shared by tryToAssociate()'s allocation path and
		 * allocateNewEventID(). The caller must hold _associationMutex.
		 * @param ep The EventParameters holding the origin and its picks.
		 * @param org The origin.
		 * @param cache The picks of \p org. Moved into the reservation.
		 * @param forceFresh Always allocate a new eventID, skipping existing
		 *                   reservations.
		 * @return The reserved eventID or an empty string if none is available.
		 */
		std::string reserveEventID(const DataModel::EventParameters *ep,
		                           DataModel::Origin *org,
		                           EventInformation::PickCache &cache,
		                           bool forceFresh = false);

		/**
		 * @brief Shared matching predicate used by both the in-memory and the
		 *        persistent match paths.
		 * Picks are compared by publicID or, if
		 * eventAssociation.maximumMatchingArrivalTimeDiff >= 0, by network.station,
		 * phase and time, which also matches picks of different systems.
		 * @param incoming The origin to match.
		 * @param incomingPicks The picks of \p incoming. Only used for time based
		 *                      pick comparison.
		 * @param candidate The origin of a reservation.
		 * @param candidatePicks The picks of \p candidate.
		 * @return True if \p candidate matches \p incoming by shared picks or by
		 *         epicenter/time within the configured limits.
		 */
		bool matchOrigin(
			DataModel::Origin *incoming,
			const EventInformation::PickCache &incomingPicks,
			DataModel::Origin *candidate,
			const EventInformation::PickCache &candidatePicks) const;

		/**
		 * @brief Collects the picks referenced by the arrivals of an origin.
		 * Picks are taken from the object cache and loaded from the database if
		 * necessary.
		 * @param origin The origin.
		 * @param picks The map receiving the picks, keyed by publicID.
		 */
		void collectPicks(DataModel::Origin *origin,
		                  EventInformation::PickCache &picks);

		/**
		 * @brief Decrements the TTL on every cached allocation and drops expired
		 *        entries.
		 * Called from handleTimeout(). The caller must hold _associationMutex.
		 */
		void cleanUpAllocatedEventIDs();


	private:
		struct TodoEntry {
			TodoEntry(DataModel::PublicObjectPtr p,
			          DataModel::PublicObjectPtr t = NULL) : primary(p), triggered(t) {}
			DataModel::PublicObjectPtr primary;
			DataModel::PublicObjectPtr triggered;

			DataModel::PublicObject *get() const { return primary.get(); }

			DataModel::PublicObject *operator->() const {
				return primary.get();
			}

			bool operator==(const TodoEntry &other) const {
				return primary == other.primary;
			}

			bool operator<(const TodoEntry &other) const {
				return primary < other.primary;
			}
		};

		typedef DataModel::PublicObjectTimeSpanBuffer Cache;
		typedef std::map<std::string, EventInformationPtr> EventMap;

		// Bit more complicated class to avoid duplicates and to maintain
		// the order of incoming requests
		class TodoList {
			public:
				typedef std::deque<TodoEntry>::iterator iterator;

				void insert(const TodoEntry &e) {
					std::pair<std::set<DataModel::PublicObject*>::iterator, bool> itp;
					itp = _register.insert(e.primary.get());
					if ( !itp.second ) return;
					_entries.push_back(e);
				}

				iterator begin() { return _entries.begin(); }
				iterator end() { return _entries.end(); }

				iterator find(const TodoEntry &e) {
					return std::find(_entries.begin(), _entries.end(), e);
				}

				void erase(const iterator &it) {
					_register.erase(_register.find(it->primary.get()));
					_entries.erase(it);
				}

				void clear() {
					_register.clear();
					_entries.clear();
				}

			private:
				std::set<DataModel::PublicObject*> _register;
				std::deque<TodoEntry> _entries;
		};

		//typedef std::set<TodoEntry> TodoList;

		struct DelayedObject {
			DelayedObject(const DataModel::PublicObjectPtr &o, int t)
			: obj(o), timeout(t){}

			DataModel::PublicObjectPtr obj;
			int timeout;
		};

		struct DelayedEventUpdate {
			DelayedEventUpdate(const std::string &eid, int t, DelayReason r)
			: id(eid), timeout(t), reason(r) {}

			std::string id;
			int timeout;
			DelayReason reason;
		};

		/**
		 * @brief Cache entry tracking an eventID reserved on behalf of a secondary
		 *        instance along with the foreign origin that triggered the
		 *        reservation.
		 * When a local origin later matches the foreign one, the cached eventID is
		 * reused so that the main instance and the secondary instance converge on
		 * the same identifier.
		 */
		struct AllocatedEventID {
			AllocatedEventID(const std::string &id,
			                 const DataModel::OriginPtr &org,
			                 EventInformation::PickCache pc,
			                 int t)
			: eventID(id), origin(org), picks(std::move(pc)), timeout(t) {}

			std::string                 eventID;
			DataModel::OriginPtr        origin;
			EventInformation::PickCache picks;
			int                         timeout;
		};

		typedef std::list<DelayedObject> DelayBuffer;
		typedef std::list<DelayedEventUpdate> DelayEventBuffer;
		typedef std::list<AllocatedEventID> AllocatedEventIDBuffer;
		typedef std::set<std::string> IDSet;

		typedef std::list<EventProcessorPtr> EventProcessors;

		Client::PacketCPtr            _lastNetworkMessage;
		Cache                         _cache;
		Util::StopWatch               _timer;

		Config                        _config;
		EventProcessors               _processors;
		ScoreProcessorPtr             _score;

		EventMap                      _events;
		DataModel::EventParametersPtr _ep;
		DataModel::JournalingPtr      _journal;

		TodoList                      _adds;
		TodoList                      _updates;
		TodoList                      _realUpdates;
		IDSet                         _originBlackList;
		DelayBuffer                   _delayBuffer;
		DelayEventBuffer              _delayEventBuffer;
		AllocatedEventIDBuffer        _allocatedEventIDs;

#ifdef SCEVENT_WITH_SQLITE3
		/**
		 * @brief Optional persistent backing store for reserved eventIDs, enabled
		 *        via eventIDSync.db.
		 * Survives restarts and can hold a much larger reservation set than the
		 * in-memory buffer above. Only available when scevent is built with SQLite3
		 * support (SCEVENT_WITH_SQLITE3).
		 */
		AllocationStorePtr            _allocationStore;
		/**
		 * @brief Prune store once every minute.
		 */
		OPT(Core::Time)               _allocationStorePruneTime;
#endif

		Seiscomp::Wired::ServerPtr    _restAPI;
		std::thread                   _restAPIThread;
		mutable std::mutex            _associationMutex;

		Logging::Channel             *_infoChannel{nullptr};
		Logging::Output              *_infoOutput{nullptr};

		ObjectLog                    *_inputOrigin;
		ObjectLog                    *_inputMagnitude;
		ObjectLog                    *_inputFocalMechanism;
		ObjectLog                    *_inputMomentTensor;
		ObjectLog                    *_inputOriginRef;
		ObjectLog                    *_inputFMRef;
		ObjectLog                    *_inputEvent;
		ObjectLog                    *_inputJournal;
		ObjectLog                    *_outputEvent;
		ObjectLog                    *_outputOriginRef;
		ObjectLog                    *_outputFMRef;
};


}
}

#endif
