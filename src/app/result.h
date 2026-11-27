// A step's outcome: a problem code the page explains ("problem_*" in ui/app/texts) and a detail for the log.
#pragma once
#include <string>
#include <utility>

struct Result {
    bool ok = true;
    bool cancelled = false;  // nothing is broken and it can go on later
    std::string problem;
    std::string detail;

    static Result success() { return Result(); }

    static Result failure(std::string problem_code, std::string details) {
        Result result;
        result.ok = false;
        result.problem = std::move(problem_code);
        result.detail = std::move(details);
        return result;
    }

    static Result stopped() {
        Result result;
        result.ok = false;
        result.cancelled = true;
        return result;
    }
};
