#pragma once
#include "apps/editor/core/ProjectFileEdits.h"
#include "engine/data/Json.h"
#include "engine/data/Sha256.h"
#include "tools/migrate/ProjectMigrate.h"
#include <optional>
#include <stdexcept>
#include <utility>

namespace aiverse::studio {

// Retain only a fingerprint. Apply rebuilds the exact native plan and the
// document journal rechecks the before bytes again during publication.
class StudioProjectMigration {
    using Digest = std::array<uint8_t, 32>;
    struct Review {
        std::string project, lifetime, ticket;
        Digest digest;
    };
    std::optional<Review> review_;
    uint64_t serial_ = 0;

    static Digest fingerprint(const migrate::MigrationPlan& plan) {
        data::Sha256 hash;
        auto feed = [&](const std::string& text) {
            const uint64_t size = text.size();
            hash.update(&size, sizeof(size));
            hash.update(text.data(), text.size());
        };
        feed(plan.report.toJson().dump(-1));
        for (const auto& edit : plan.edits) {
            feed(edit.path.generic_string());
            feed(edit.create ? "create" : "replace");
            feed(edit.before);
            feed(edit.after);
        }
        return hash.finish();
    }

public:
    Json run(const std::string& project, const std::string& lifetime, const std::string& engineVersion,
             const Json& params, bool apply) {
        if (project.empty() || params.getStr("expectedProject") != project ||
            lifetime.empty() || params.getStr("expectedLifetime") != lifetime)
            throw std::runtime_error("The project changed. Review the migration again.");
        auto previous = std::exchange(review_, std::nullopt);
        if (apply && (!previous || previous->project != project || previous->lifetime != lifetime ||
                      !params.getBool("confirmed") || params.getStr("ticket") != previous->ticket))
            throw std::runtime_error("Confirm a fresh migration preview for this project.");
        auto plan = migrate::reviewProject(project, engineVersion);
        auto& report = plan.report;
        if (report.errors.empty() && report.fromFormat >= report.toFormat)
            report.errors.push_back("This project no longer needs migration. Reopen it.");
        for (const auto& edit : plan.edits) {
            const auto status = std::filesystem::symlink_status(edit.path);
            if (edit.create ? std::filesystem::exists(status) : !std::filesystem::is_regular_file(status)) {
                report.errors.push_back("Use a writable project copy with regular files and a free descriptor name.");
                break;
            }
        }
        if (!apply) {
            Json payload = report.toJson();
            if (report.errors.empty() && !plan.edits.empty()) {
                review_ = Review{project, lifetime, std::to_string(++serial_), fingerprint(plan)};
                payload.set("ticket", Json::string(review_->ticket));
            }
            return payload;
        }
        if (!report.errors.empty() || plan.edits.empty() || previous->digest != fingerprint(plan))
            throw std::runtime_error("Files or migration steps changed. Review the migration again.");
        std::vector<editor::ProjectFileEdit> edits;
        for (auto& edit : plan.edits) {
            edits.push_back({std::move(edit.path), std::move(edit.before), std::move(edit.after)});
            edits.back().createOnly = edit.create;
        }
        editor::applyProjectFileEdits(project, edits);
        report.dryRun = false;
        report.applied = true;
        return report.toJson();
    }
};

} // namespace aiverse::studio
