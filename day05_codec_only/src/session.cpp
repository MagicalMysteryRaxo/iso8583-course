#include "session.hpp"
#include "logger.hpp"
#include "iso8583_parser.hpp"
#include "policy.hpp"
#include <stdexcept>
#include <string>
#include <algorithm>
#include <unistd.h>
#include <ctime>
#include <cstdlib>
#include <cstdint>
#include <memory>
namespace payment_gateway
{
    namespace
    {
        std::string now_utc()
        {
            const auto t = std::time(nullptr);
            std::tm tm{};
            gmtime_r(&t, &tm);
            char buffer[32];
            std::strftime(buffer, sizeof(buffer), "%Y-%m-%dT%H:%M:%SZ", &tm);
            return buffer;
        }
        std::string transaction_date(const std::string &mmdd)
        {
            if (mmdd.size() != 4 || mmdd.find_first_not_of("0123456789") != std::string::npos)
                throw DatabaseError("invalid transaction date");
            const int mm = std::stoi(mmdd.substr(0, 2)), dd = std::stoi(mmdd.substr(2, 2));
            if (mm < 1 || mm > 12 || dd < 1 || dd > 31)
                throw DatabaseError("invalid transaction date");
            std::time_t current = std::time(nullptr);
            std::tm now{};
            gmtime_r(&current, &now);
            std::tm candidate = now;
            candidate.tm_mon = mm - 1;
            candidate.tm_mday = dd;
            candidate.tm_hour = 12;
            candidate.tm_min = 0;
            candidate.tm_sec = 0;
            candidate.tm_isdst = 0;
            std::time_t timestamp = timegm(&candidate);
            if (timestamp > current + 15552000)
                candidate.tm_year -= 1;
            else if (timestamp < current - 15552000)
                candidate.tm_year += 1;
            candidate.tm_hour = 12;
            timestamp = timegm(&candidate);
            std::tm checked{};
            gmtime_r(&timestamp, &checked);
            if (checked.tm_mon != mm - 1 || checked.tm_mday != dd)
                throw DatabaseError("invalid transaction date");
            char result[11];
            std::strftime(result, sizeof(result), "%Y-%m-%d", &checked);
            return result;
        }
        std::string right_trim(std::string v)
        {
            while (!v.empty() && v.back() == ' ')
                v.pop_back();
            return v;
        }

        std::string compose_local_response(const ParsedMessage &request, const std::string &response_code)
        {
            ParsedMessage response{};

            if (request.mti == "0100")
            {
                response.mti = "0110";
            }
            else if (request.mti == "0200")
            {
                response.mti = "0210";
            }
            else
            {
                throw ComposeError("Unsupported request MTI");
            }

            // Copy relevant non-sensitive request fields.
            for (int de : {3, 4, 7, 11, 12, 13, 37, 41, 42, 49})
            {
                if (request.present[de])
                {
                    response.present[de] = true;
                    response.fields[de] = request.fields[de];
                }
            }

            // Set the local response code.
            response.present[39] = true;
            response.fields[39] = response_code;

            static const Iso8583Parser parser{};

            const std::string payload = parser.compose(response);

            if (payload.empty() || payload.size() > 65535)
            {
                throw ComposeError("Invalid response size");
            }

            // Create the two-byte TCP length prefix.
            std::string frame;

            frame.push_back(
                static_cast<char>((payload.size() >> 8U) & 0xFF));

            frame.push_back(
                static_cast<char>(payload.size() & 0xFF));

            frame += payload;

            return frame;
        }

    }
    void Session::record_transaction(const ParsedMessage &msg, const char *direction)
    {
        if (!database_)
            return;
        static constexpr struct
        {
            const char *req;
            const char *response;
            const char *op;
        } types[] = {
            {"0100", "0110", "AUTHORIZATION"},
            {"0200", "0210", "FINANCIAL"},
            {"0220", "0230", "ADVICE"},
            {"0420", "0430", "REVERSAL"}};
        const bool is_request = std::string(direction) == "request";
        const char *operation = nullptr;
        for (const auto &type : types)
        {
            if (msg.mti == (is_request ? type.req : type.response))
            {
                operation = type.op;
                break;
            }
        }
        if (!operation)
            return;
        if (!msg.present[11] || !msg.present[37] || !msg.present[13])
            return;
        const std::string &stan = msg.fields[11];
        const std::string &rrn = msg.fields[37];
        const std::string day = transaction_date(msg.fields[13]);
        auto tx = database_->begin_transaction();
        if (is_request)
        {
            auto existing = database_->prepare(
                "SELECT id FROM transactions WHERE stan=:stan AND rrn=:rrn "
                "AND transaction_date=:day AND operation=:operation LIMIT 1");
            existing.bind(":stan", std::string_view(stan));
            existing.bind(":rrn", std::string_view(rrn));
            existing.bind(":day", std::string_view(day));
            existing.bind(":operation", std::string_view(operation));
            if (existing.step())
            {
                tx.commit();
                return;
            }
            if (!msg.present[4])
                return;
            const auto amount = static_cast<std::int64_t>(std::stoll(msg.fields[4]));
            auto insert = database_->prepare(
                "INSERT INTO transactions(stan,rrn,transaction_date,cardholder_ref,merchant_ref,"
                "operation,amount_minor,currency,status,outcome_code,created_at,completed_at) "
                "VALUES(:stan,:rrn,:day,NULL,:merchant,:op,:amount,:currency,'PENDING',NULL,:created,NULL)");
            insert.bind(":stan", std::string_view(stan));
            insert.bind(":rrn", std::string_view(rrn));
            insert.bind(":day", std::string_view(day));
            insert.bind(":merchant", std::string_view(msg.present[42] ? right_trim(msg.fields[42]) : ""));
            insert.bind(":op", std::string_view(operation));
            insert.bind(":amount", amount);
            insert.bind(":currency", std::string_view(msg.present[49] ? msg.fields[49] : ""));
            const std::string received = now_utc();
            insert.bind(":created", std::string_view(received));
            (void)insert.step();
        }
        else
        {
            if (!msg.present[39])
                return;
            auto update = database_->prepare(
                "UPDATE transactions SET status=:status, outcome_code=:code,completed_at=:completed "
                "WHERE id=(SELECT id FROM transactions WHERE stan=:stan AND rrn=:rrn "
                "AND transaction_date=:day AND operation=:operation ORDER BY id DESC LIMIT 1) "
                "AND status='PENDING'");
            const std::string status = msg.fields[39] == "00" ? "APPROVED" : "DECLINED";
            update.bind(":status", std::string_view(status));
            update.bind(":code", std::string_view(msg.fields[39]));
            const std::string completed = now_utc();
            update.bind(":completed", std::string_view(completed));
            update.bind(":stan", std::string_view(stan));
            update.bind(":rrn", std::string_view(rrn));
            update.bind(":day", std::string_view(day));
            update.bind(":operation", std::string_view(operation));
            (void)update.step();
        }
        tx.commit();
    }
    void Session::record_local_decline(
        const ParsedMessage &message,
        const std::string &response_code)
    {
        if (!database_)
        {
            throw DatabaseError("Database unavailable");
        }

        if (!message.present[11] ||
            !message.present[37] ||
            !message.present[13] ||
            !message.present[4])
        {

            throw DatabaseError("Missing transaction fields");
        }

        const std::string operation =
            message.mti == "0100"
                ? "AUTHORIZATION"
                : "FINANCIAL";

        const std::string day =
            transaction_date(message.fields[13]);

        const std::string completed = now_utc();

        const auto amount = static_cast<std::int64_t>(
            std::stoll(message.fields[4]));

        auto transaction = database_->begin_transaction();

        // Check whether the transaction already exists.
        bool exists = false;

        {
            auto existing = database_->prepare(
                "SELECT id FROM transactions "
                "WHERE stan = :stan "
                "AND rrn = :rrn "
                "AND transaction_date = :day "
                "AND operation = :operation "
                "ORDER BY id DESC LIMIT 1");

            existing.bind(":stan",
                          std::string_view(message.fields[11]));

            existing.bind(":rrn",
                          std::string_view(message.fields[37]));

            existing.bind(":day",
                          std::string_view(day));

            existing.bind(":operation",
                          std::string_view(operation));

            if (existing.step())
            {
                exists = true;
            }
        }

        if (exists)
        {

            // Update the existing transaction.
            auto update = database_->prepare(
                "UPDATE transactions "
                "SET status = 'DECLINED', "
                "outcome_code = :code, "
                "completed_at = :completed "
                "WHERE id = ("
                "SELECT id FROM transactions "
                "WHERE stan = :stan "
                "AND rrn = :rrn "
                "AND transaction_date = :day "
                "AND operation = :operation "
                "ORDER BY id DESC LIMIT 1)");

            update.bind(":code",
                        std::string_view(response_code));

            update.bind(":completed",
                        std::string_view(completed));

            update.bind(":stan",
                        std::string_view(message.fields[11]));

            update.bind(":rrn",
                        std::string_view(message.fields[37]));

            update.bind(":day",
                        std::string_view(day));

            update.bind(":operation",
                        std::string_view(operation));

            (void)update.step();
        }
        else
        {

            // Insert directly as DECLINED.
            auto insert = database_->prepare(
                "INSERT INTO transactions("
                "stan, rrn, transaction_date, "
                "cardholder_ref, merchant_ref, "
                "operation, amount_minor, currency, "
                "status, outcome_code, "
                "created_at, completed_at) "
                "VALUES("
                ":stan, :rrn, :day, NULL, :merchant, "
                ":operation, :amount, :currency, "
                "'DECLINED', :code, :created, :completed)");

            insert.bind(":stan",
                        std::string_view(message.fields[11]));

            insert.bind(":rrn",
                        std::string_view(message.fields[37]));

            insert.bind(":day",
                        std::string_view(day));

            insert.bind(":merchant",
                        std::string_view(message.fields[42]));

            insert.bind(":operation",
                        std::string_view(operation));

            insert.bind(":amount", amount);

            insert.bind(":currency",
                        std::string_view(
                            message.present[49]
                                ? message.fields[49]
                                : ""));

            insert.bind(":code",
                        std::string_view(response_code));

            insert.bind(":created",
                        std::string_view(completed));

            insert.bind(":completed",
                        std::string_view(completed));

            (void)insert.step();
        }

        transaction.commit();
    }
    namespace
    {
        std::chrono::milliseconds limit(const char *name, int fallback)
        {
            const char *value = std::getenv(name);
            if (value)
                try
                {
                    std::size_t n = 0;
                    auto v = std::stoll(value, &n);
                    if (n == std::string(value).size() && v > 0 && v <= 600000)
                        return std::chrono::milliseconds(v);
                }
                catch (...)
                {
                }
            return std::chrono::milliseconds(fallback);
        }
        std::string key(const ParsedMessage &m, bool request)
        {
            std::string type = m.mti;
            if (request && type.size() == 4 && type[2] == '0')
                type[2] = '1';
            else if (request && type.size() == 4 && type[2] == '2')
                type[2] = '3';
            return type + "|" + m.fields[11] + "|" + m.fields[37] + "|" + m.fields[13];
        }
        void elapsed(const std::string &outcome, std::chrono::steady_clock::time_point start)
        {
            log(outcome + " elapsed_ms=" + std::to_string(std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - start).count()));
        }
    }
    Session::Session(asio::io_context &io, tcp::endpoint destination)
        : upstream_timer_(io), client_timer_(io),
          upstream_limit_(limit("ISO8583_UPSTREAM_TIMEOUT_MS", 3000)),
          client_limit_(limit("ISO8583_CLIENT_WRITE_TIMEOUT_MS", 3000)),
          client_(io), authorizer_(io), destination_(destination)
    {
        const char *path = std::getenv("ISO8583_DB_PATH");
        if (path && *path)
            try
            {
                database_ = std::make_unique<Database>(path);
            }
            catch (const std::exception &)
            {
                log("Database unavailable");
            }
    }
    tcp::socket &Session::client() { return client_; }
    void Session::start() { read_client(); }
    void Session::arm_upstream()
    {
        upstream_timer_.cancel();
        if (outstanding_.empty() || stopped_)
            return;
        upstream_timer_.expires_at(outstanding_.front().start + upstream_limit_);
        auto self = shared_from_this();
        upstream_timer_.async_wait([self](const boost::system::error_code &e)
                                   {
            if(!e && !self->stopped_ && !self->outstanding_.empty() && Clock::now() >= self->outstanding_.front().start+self->upstream_limit_) {
                elapsed("upstream timeout; outcome unknown",self->outstanding_.front().start);
                self->stop();
            } });
    }
    void Session::forward_frame(std::shared_ptr<std::string> frame)
    {
        auto self = shared_from_this();
        if (authorizer_eof_)
        {
            log("Upstream unavailable; outcome unknown");
            stop();
            return;
        }
        if (!connected_)
        {
            authorizer_.async_connect(destination_, [self, frame](const boost::system::error_code &e)
                                      {
                if(self->stopped_) return;
                if(e) { log("Upstream connection failed"); self->stop(); return; }
                self->connected_=true;
                self->read_authorizer();
                self->forward_frame(frame); });
            return;
        }
        asio::async_write(authorizer_, asio::buffer(*frame), [self, frame](const boost::system::error_code &e, std::size_t)
                          {
            if(self->stopped_) return;
            if(e) { log("Upstream write failed; outcome unknown"); self->stop(); return; }
            self->process_client_frames(); });
    }
    void Session::read_client()
    {

        auto self = shared_from_this();

        client_.async_read_some(
            asio::buffer(to_authorizer_),
            [self](const boost::system::error_code &error,
                   std::size_t bytes)
            {
                if (self->stopped_)
                    return;

                if (bytes > 0)
                {
                    self->pending_requests_.append(
                        self->to_authorizer_.data(), bytes);
                }

                if (error == asio::error::eof)
                {
                    self->client_eof_ = true;
                }
                else if (error)
                {
                    self->stop();
                    return;
                }

                self->process_client_frames();
            });
    }

    void Session::process_client_frames()
    {

        if (stopped_)
            return;

        if (client_write_queue_.size() >= 32 || outstanding_.size() >= 32)
        {
            request_paused_ = true;
            return;
        }
        request_paused_ = false;
        constexpr std::size_t header_size = 2;

        // Wait until we have a complete header.
        if (pending_requests_.size() < header_size)
        {

            if (client_eof_)
            {
                if (!pending_requests_.empty())
                {
                    log("Truncated frame header");
                    stop();
                    return;
                }

                if (connected_ && !upstream_send_closed_)
                {
                    half_close(authorizer_);
                    upstream_send_closed_ = true;
                }
                if (!connected_)
                    authorizer_eof_ = true;
                finish_if_done();
            }
            else
            {
                read_client();
            }

            return;
        }

        // Decode the two-byte length prefix.
        const auto b0 =
            static_cast<unsigned char>(pending_requests_[0]);

        const auto b1 =
            static_cast<unsigned char>(pending_requests_[1]);

        const std::size_t length =
            (static_cast<std::size_t>(b0) << 8U) | b1;

        // Reject an invalid frame length.
        if (length == 0)
        {
            log("Invalid frame length");
            stop();
            return;
        }

        const std::size_t frame_size = header_size + length;

        // Wait until the entire frame has arrived.
        if (pending_requests_.size() < frame_size)
        {

            if (client_eof_)
            {
                log("Truncated frame payload");
                stop();
            }
            else
            {
                read_client();
            }

            return;
        }

        // Extract the complete original frame.
        auto frame = std::make_shared<std::string>(
            pending_requests_.substr(0, frame_size));

        pending_requests_.erase(0, frame_size);

        const auto started = Clock::now();
        // Parse the payload without the length prefix.
        try
        {
            static const Iso8583Parser parser{};

            const auto message =
                parser.parse(frame->substr(header_size));
            const auto decision =
                evaluate_policy(message, database_.get());

            if (!decision.allowed)
            {

                if (!message.present[11] || !message.present[37])
                {
                    log("Missing response correlation fields");
                    stop();
                    return;
                }

                const std::string response =
                    compose_local_response(
                        message,
                        decision.response_code);

                log("Local rejection: DE39=" +
                    decision.response_code +
                    " reason=" + decision.reason);

                if (decision.response_code == "61" ||
                    decision.response_code == "14" ||
                    decision.response_code == "03" ||
                    (decision.response_code == "30" && message.present[4] && message.present[13]))
                {

                    record_local_decline(
                        message,
                        decision.response_code);
                }
                queue_client_write(response);
                elapsed("local DE39=" + decision.response_code, started);

                auto self = shared_from_this();

                asio::post(client_.get_executor(), [self]()
                           { self->process_client_frames(); });

                return;
            }
            try
            {
                record_transaction(message, "request");
            }
            catch (const std::exception &)
            {
                log("Database persistence failed");
            }
            outstanding_.push_back({key(message, true), started});
            arm_upstream();
        }
        catch (const ParseError &)
        {
            log("Invalid ISO8583 request");
            stop();
            return;
        }

        catch (const DatabaseError &)
        {
            log("Policy database failure");
            stop();
            return;
        }

        catch (const ComposeError &)
        {
            log("Unable to compose local response");
            stop();
            return;
        }

        forward_frame(frame);
    }

    void Session::queue_client_write(std::string frame, std::function<void()> done)
    {

        if (stopped_)
            return;

        if (client_write_queue_.size() >= 256)
        {
            log("Client queue capacity exceeded");
            stop();
            return;
        }
        client_write_queue_.push_back(
            {std::make_shared<std::string>(std::move(frame)), std::move(done)});

        if (!client_write_active_)
        {
            write_next_client();
        }
    }

    void Session::write_next_client()
    {

        if (stopped_)
            return;

        if (client_write_queue_.empty())
        {

            client_write_active_ = false;

            if (authorizer_eof_ && client_eof_)
            {
                half_close(client_);
                finish_if_done();
            }

            return;
        }

        client_write_active_ = true;

        auto self = shared_from_this();
        auto frame = client_write_queue_.front().frame;
        client_timer_.expires_after(client_limit_);
        client_timer_.async_wait([self](const boost::system::error_code &e)
                                 {if(!e && !self->stopped_ && Clock::now() >= self->client_timer_.expiry()) {log("Client write timeout");self->stop();} });

        asio::async_write(
            client_,
            asio::buffer(*frame),
            [self, frame](
                const boost::system::error_code &error,
                std::size_t)
            {
                if (self->stopped_)
                    return;

                if (error)
                {
                    self->stop();
                    return;
                }

                self->client_timer_.cancel();
                auto done = std::move(self->client_write_queue_.front().done);
                self->client_write_queue_.pop_front();
                if (done)
                    done();
                if (self->request_paused_)
                    self->process_client_frames();
                if (self->response_paused_ && self->client_write_queue_.size() < 32)
                    self->read_authorizer();

                self->write_next_client();
            });
    }
    void Session::read_authorizer()
    {
        if (stopped_)
            return;
        response_paused_ = false;
        if (client_write_queue_.size() >= 32)
        {
            response_paused_ = true;
            return;
        }

        auto self = shared_from_this();

        authorizer_.async_read_some(
            asio::buffer(to_client_),
            [self](const boost::system::error_code &error,
                   std::size_t bytes)
            {
                if (self->stopped_)
                    return;

                if (bytes > 0)
                {
                    self->pending_responses_.append(
                        self->to_client_.data(), bytes);
                }

                while (self->pending_responses_.size() >= 2)
                {

                    const auto b0 = static_cast<unsigned char>(
                        self->pending_responses_[0]);

                    const auto b1 = static_cast<unsigned char>(
                        self->pending_responses_[1]);

                    const std::size_t length =
                        (static_cast<std::size_t>(b0) << 8U) | b1;

                    if (length == 0)
                    {
                        log("Invalid upstream frame length");
                        self->stop();
                        return;
                    }

                    const std::size_t frame_size = length + 2;

                    if (self->pending_responses_.size() < frame_size)
                    {
                        break;
                    }

                    std::string frame =
                        self->pending_responses_.substr(0, frame_size);

                    self->pending_responses_.erase(0, frame_size);

                    std::function<void()> done;
                    try
                    {
                        static const Iso8583Parser parser{};

                        const auto message =
                            parser.parse(frame.substr(2));
                        auto k = key(message, false);
                        auto it = std::find_if(self->outstanding_.begin(), self->outstanding_.end(), [&](const Pending &p)
                                               { return p.key == k; });
                        if (it != self->outstanding_.end())
                        {
                            auto start = it->start;
                            done = [start]
                            { elapsed("upstream response sent", start); };
                            self->outstanding_.erase(it);
                            self->arm_upstream();
                        }

                        try
                        {
                            self->record_transaction(
                                message, "response");
                        }
                        catch (const std::exception &)
                        {
                            log("Database persistence failed");
                        }
                    }
                    catch (const ParseError &)
                    {
                        log("Invalid upstream ISO8583 response");
                        self->stop();
                        return;
                    }

                    self->queue_client_write(std::move(frame), std::move(done));
                    if (self->request_paused_)
                        self->process_client_frames();
                }

                if (error == asio::error::eof)
                {

                    if (!self->pending_responses_.empty())
                    {
                        log("Truncated upstream response");
                        self->stop();
                        return;
                    }

                    self->authorizer_eof_ = true;
                    if (!self->outstanding_.empty())
                    {
                        log("Upstream EOF; outcome unknown");
                        self->stop();
                        return;
                    }

                    if (!self->client_write_active_ && self->client_eof_)
                    {
                        self->half_close(self->client_);
                        self->finish_if_done();
                    }
                }
                else if (error)
                {
                    self->stop();
                }
                else
                {
                    self->read_authorizer();
                }
            });
    }
    void Session::half_close(tcp::socket &socket)
    {
        boost::system::error_code ignored;
        socket.shutdown(tcp::socket::shutdown_send, ignored);
    }
    void Session::finish_if_done()
    {
        if (client_eof_ &&
            authorizer_eof_ &&
            !client_write_active_ &&
            client_write_queue_.empty())
        {

            stop();
        }
    }
    void Session::stop()
    {
        if (stopped_)
            return;
        stopped_ = true;
        upstream_timer_.cancel();
        client_timer_.cancel();
        boost::system::error_code ignored;
        client_.close(ignored);
        authorizer_.close(ignored);
    }
    void serve_client(tcp::socket::native_handle_type fd, tcp::endpoint destination)
    {
        try
        {
            asio::io_context io;
            auto session = std::make_shared<Session>(io, destination);
            boost::system::error_code error;
            session->client().assign(tcp::v4(), fd, error);
            if (error)
            {
                ::close(fd);
                throw std::runtime_error("Socket assignment: " + error.message());
            }
            session->start();
            io.run();
        }
        catch (const std::exception &)
        {
            log("Session failure");
        }
    }
}
