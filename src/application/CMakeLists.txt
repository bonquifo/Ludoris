# U1: what each screen shows, assembled from the backend services. No Qt: the desktop shell only draws these structs, so
# everything here is testable headless.
ludoris_add_library(ludoris_application LINK ludoris_domain ludoris_platform ludoris_storage ludoris_inventory
                    ludoris_inspection ludoris_capture ludoris_analysis)
