#include <pqxx/pqxx>
#include <iostream>
#include <limits>

//  Печать результата
static void printResult(const pqxx::result &r, int max_rows = 50)
{
    if (r.empty())
    {
        std::cout << "(no rows)\n";
        return;
    }

    // Заголовки
    for (pqxx::row::size_type i = 0; i < r.columns(); ++i)
    {
        std::cout << r.column_name(i);
        if (i + 1 < r.columns())
            std::cout << " | ";
    }
    std::cout << "\n";

    // Строки
    int count = 0;
    for (const auto &row : r)
    {
        for (pqxx::row::size_type i = 0; i < row.size(); ++i)
        {
            std::cout << (row[i].is_null() ? "NULL" : row[i].c_str());
            if (i + 1 < row.size())
                std::cout << " | ";
        }
        std::cout << "\n";
        if (++count >= max_rows)
        {
            std::cout << "... (truncated)\n";
            break;
        }
    }
}

//  Регистрация 10 запросов
static void prepareQueries(pqxx::connection &c)
{

    // 1) Питомцы + владельцы
    c.prepare("q1", R"SQL(
        SELECT p.pet_id, p.name AS pet, p.species,
               o.full_name AS owner
        FROM pets p
        JOIN owners o ON o.owner_id = p.owner_id
        ORDER BY o.full_name, p.name
    )SQL");

    // 2) История прививок питомца (pet_id = 1)
    c.prepare("q2", R"SQL(
        SELECT p.name AS pet,
               v.vaccine_name, v.vaccinated_on, v.valid_until
        FROM vaccinations v
        JOIN pets p ON p.pet_id = v.pet_id
        WHERE p.pet_id = 1
        ORDER BY v.vaccinated_on DESC
    )SQL");

    // 3) Прививки, истекающие в ближайшие 60 дней
    c.prepare("q3", R"SQL(
        SELECT p.name, v.vaccine_name, v.valid_until
        FROM vaccinations v
        JOIN pets p ON p.pet_id = v.pet_id
        WHERE v.valid_until <= CURRENT_DATE + INTERVAL '60 days'
        ORDER BY v.valid_until
    )SQL");

    // 4) Расходы по владельцам (COUNT + SUM)
    c.prepare("q4", R"SQL(
        SELECT o.full_name,
               COUNT(m.record_id) AS visits,
               COALESCE(SUM(m.cost),0) AS total_cost
        FROM owners o
        JOIN pets p ON p.owner_id = o.owner_id
        LEFT JOIN medical_records m ON m.pet_id = p.pet_id
        GROUP BY o.full_name
        ORDER BY total_cost DESC
    )SQL");

    // 5) Питомцы с более чем 1 визитом (HAVING)
    c.prepare("q5", R"SQL(
        SELECT p.name, COUNT(m.record_id) AS visits
        FROM pets p
        JOIN medical_records m ON m.pet_id = p.pet_id
        GROUP BY p.name
        HAVING COUNT(m.record_id) > 1
    )SQL");

    // 6) Последний визит каждого питомца (подзапрос)
    c.prepare("q6", R"SQL(
        SELECT p.name, MAX(m.visit_time) AS last_visit
        FROM pets p
        LEFT JOIN medical_records m ON m.pet_id = p.pet_id
        GROUP BY p.name
        ORDER BY last_visit DESC NULLS LAST
    )SQL");

    // 7) Питомцы без визитов за 6 месяцев
    c.prepare("q7", R"SQL(
        SELECT p.name, o.full_name AS owner
        FROM pets p
        JOIN owners o ON o.owner_id = p.owner_id
        LEFT JOIN medical_records m
          ON m.pet_id = p.pet_id
         AND m.visit_time >= now() - interval '6 months'
        WHERE m.record_id IS NULL
    )SQL");

    // 8) Поиск по диагнозу (ILIKE)
    c.prepare("q8", R"SQL(
        SELECT p.name, m.diagnosis, m.visit_time
        FROM medical_records m
        JOIN pets p ON p.pet_id = m.pet_id
        WHERE m.diagnosis ILIKE '%check%'
        ORDER BY m.visit_time DESC
    )SQL");

    // 9) Нагрузка ветеринаров
    c.prepare("q9", R"SQL(
        SELECT v.full_name,
               COUNT(m.record_id) AS visits,
               COALESCE(SUM(m.cost),0) AS income
        FROM veterinarians v
        LEFT JOIN medical_records m ON m.vet_id = v.vet_id
        GROUP BY v.full_name
        ORDER BY visits DESC
    )SQL");

    // 10) Топ-2 самых дорогих визита каждого питомца (оконная функция)
    c.prepare("q10", R"SQL(
        SELECT pet_name, cost, visit_time
        FROM (
            SELECT p.name AS pet_name,
                   m.cost,
                   m.visit_time,
                   ROW_NUMBER() OVER (PARTITION BY p.pet_id ORDER BY m.cost DESC) AS rn
            FROM pets p
            JOIN medical_records m ON m.pet_id = p.pet_id
        ) t
        WHERE rn <= 2
        ORDER BY pet_name, cost DESC
    )SQL");
}

int main()
{
    const std::string conn_str =
        "host=localhost host=5432 dbname=petsdb user=pets_app password=pets_app_pass";

    try
    {
        pqxx::connection conn(conn_str);
        prepareQueries(conn);
        pqxx::work tx(conn);

        while (true)
        {
            std::cout << "\n=== PetsDB: 10 запросов ===\n"
                         "1  - Питомцы + владельцы\n"
                         "2  - История прививок (pet_id = 1)\n"
                         "3  - Прививки, истекающие скоро\n"
                         "4  - Расходы по владельцам\n"
                         "5  - Питомцы с >1 визитом\n"
                         "6  - Последний визит питомцев\n"
                         "7  - Питомцы без визитов 6 мес\n"
                         "8  - Поиск по диагнозу\n"
                         "9  - Нагрузка ветеринаров\n"
                         "10 - Топ дорогих визитов\n"
                         "0  - Выход\n> ";

            int cmd{};
            if (!(std::cin >> cmd))
            {
                std::cin.clear();
                std::cin.ignore(std::numeric_limits<std::streamsize>::max(), '\n');
                continue;
            }

            if (cmd == 0)
                break;

            try
            {
                pqxx::result r;
                switch (cmd)
                {
                case 1:
                    r = tx.exec_prepared("q1");
                    break;
                case 2:
                    r = tx.exec_prepared("q2");
                    break;
                case 3:
                    r = tx.exec_prepared("q3");
                    break;
                case 4:
                    r = tx.exec_prepared("q4");
                    break;
                case 5:
                    r = tx.exec_prepared("q5");
                    break;
                case 6:
                    r = tx.exec_prepared("q6");
                    break;
                case 7:
                    r = tx.exec_prepared("q7");
                    break;
                case 8:
                    r = tx.exec_prepared("q8");
                    break;
                case 9:
                    r = tx.exec_prepared("q9");
                    break;
                case 10:
                    r = tx.exec_prepared("q10");
                    break;
                default:
                    std::cout << "Нет такого пункта\n";
                    continue;
                }
                printResult(r);
            }
            catch (const pqxx::sql_error &e)
            {
                std::cerr << "SQL error: " << e.what() << "\n";
            }
        }

        tx.commit();
        return 0;
    }
    catch (const std::exception &e)
    {
        std::cerr << "Error: " << e.what() << "\n";
        return 1;
    }
}
